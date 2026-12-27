// PA-1c: natural cave levels (see cave_level.hpp).
//
// Pipeline: validate -> chamber graph (seeded scatter around a growing tree,
// floor levels stepping with bounded ramp grades, loops between near chambers)
// -> chamber details (irregular outlines, vaulted ceilings, ledges, floor
// hollows, grown pillars) -> one signed distance field of the void (smooth
// union of chambers and winding ramp tunnels + 3D noise) -> rock shell around it
// (cut open above the floor for previews) -> adaptive sampling + marching cubes
// -> per-vertex rock shading and floor/wall split -> puddles, stones,
// formations and props on the measured floor surface -> sockets and hashes.
#include "fuhglgraphics/procedural/cave_level.hpp"
#include "grown_detail.hpp"
#include "fuhglgraphics/procedural/marching_cubes.hpp"
#include "fuhglgraphics/procedural/medieval_props.hpp"
#include "fuhglgraphics/procedural/period_props.hpp"
#include <fuhglgraphics/math/deterministic.hpp>
#include <fuhglgraphics/math/noise.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <queue>
#include <utility>

namespace fuhglgraphics::procedural {
namespace {
using namespace grown;

// ------------------------------------------------------------------ cave description
struct Dip { float x, z, r, depth; bool river = false; bool lake = false; };
struct Pillar { float x, z, waist, foot; };
struct Niche { float x = 0, z = 0, tx = 1, tz = 0, hl = 1.3f, hd = 1.3f, fy = 0, h = 2.2f; };  ///< storage niche in a gallery wall (box)
struct NicheInfo { Niche g; unsigned tunnel = 0; float side = 1, s = 0; };
struct Chimney { float x, z, r; };  ///< skylight hole through the ceiling (closed ceiling only)
struct Chamber {
    float x = 0, z = 0, base = 0, R = 5, H = 6, angle = 0, stretch = 1, phase = 0;
    bool terrace = false;
    float tdx = 1, tdz = 0, toff = 0, th = 0;
    std::vector<Dip> dips;
    std::vector<Pillar> pillars;
    std::vector<Chimney> chimneys;
    std::vector<unsigned> tunnels;
    CaveChamberType type = CaveChamberType::Grotto;
    int depth = 0;
    bool great = false; ///< CaveLevelParams::greatHalls
};
struct Tunnel {
    unsigned a = 0, b = 0;
    float px[3]{}, pz[3]{};
    float seg[2]{}, L = 0, s0 = 0, s1 = 0, hA = 0, hB = 0, w = 1.5f, H = 3.3f, phase = 0;
    bool mine = false;  ///< mine gallery: box cross section, flat floor
    float rampAt(float s) const { return hA + (hB - hA) * smooth01(s0, s1, s); }
    /// Nearest point on the polyline in xz: distance and arc length.
    void nearest(float x, float z, float& dist, float& s) const {
        dist = 1e9f; s = 0;
        float acc = 0;
        for (int i = 0; i < 2; ++i) {
            const float ax = px[i], az = pz[i], dx = px[i + 1] - ax, dz = pz[i + 1] - az;
            const float len2 = dx * dx + dz * dz;
            const float t = len2 > 0 ? clampf(((x - ax) * dx + (z - az) * dz) / len2, 0.f, 1.f) : 0.f;
            const float qx = ax + dx * t - x, qz = az + dz * t - z;
            const float d = std::sqrt(qx * qx + qz * qz);
            if (d < dist) { dist = d; s = acc + t * seg[i]; }
            acc += seg[i];
        }
    }
    Vec3 pointAt(float s) const {
        float acc = 0;
        for (int i = 0; i < 2; ++i) {
            if (s <= acc + seg[i] || i == 1) {
                const float t = seg[i] > 0 ? clampf((s - acc) / seg[i], 0.f, 1.f) : 0.f;
                return {px[i] + (px[i + 1] - px[i]) * t, rampAt(s), pz[i] + (pz[i + 1] - pz[i]) * t};
            }
            acc += seg[i];
        }
        return {px[2], hB, pz[2]};
    }
};

/// Stream channel: polyline (x, bed, z) with arc length and water level; 2D
/// buckets of segments for fast nearest queries inside the field.
struct River {
    std::vector<Vec3> pts;       // x, bed height, z
    std::vector<float> level;    // water surface per point
    float w = .55f;              // channel half width
    float x0 = 0, z0 = 0, cell = 2.f;
    int nx = 0, nz = 0;
    std::vector<std::vector<unsigned>> buckets;
    void index() {
        float x1 = -1e9f, z1 = -1e9f;
        x0 = z0 = 1e9f;
        for (const Vec3& q : pts) { x0 = std::min(x0, q.x); z0 = std::min(z0, q.z); x1 = std::max(x1, q.x); z1 = std::max(z1, q.z); }
        x0 -= 4; z0 -= 4; x1 += 4; z1 += 4;
        nx = static_cast<int>((x1 - x0) / cell) + 1;
        nz = static_cast<int>((z1 - z0) / cell) + 1;
        buckets.assign(static_cast<std::size_t>(nx) * nz, {});
        const float reach = w + 1.6f;
        for (unsigned i = 0; i + 1 < pts.size(); ++i) {
            const float ax = std::min(pts[i].x, pts[i + 1].x) - reach, bx = std::max(pts[i].x, pts[i + 1].x) + reach;
            const float az = std::min(pts[i].z, pts[i + 1].z) - reach, bz = std::max(pts[i].z, pts[i + 1].z) + reach;
            for (int z = std::max(0, static_cast<int>((az - z0) / cell)); z <= std::min(nz - 1, static_cast<int>((bz - z0) / cell)); ++z)
                for (int x = std::max(0, static_cast<int>((ax - x0) / cell)); x <= std::min(nx - 1, static_cast<int>((bx - x0) / cell)); ++x)
                    buckets[static_cast<std::size_t>(z * nx + x)].push_back(i);
        }
    }
    /// Nearest point in xz: distance, segment, parameter. False when far away.
    bool nearest(float x, float z, float& dist, unsigned& seg, float& t) const {
        if (pts.size() < 2) return false;
        const int cx = static_cast<int>((x - x0) / cell), cz = static_cast<int>((z - z0) / cell);
        if (cx < 0 || cz < 0 || cx >= nx || cz >= nz) return false;
        dist = 1e9f;
        for (unsigned i : buckets[static_cast<std::size_t>(cz * nx + cx)]) {
            const float ax = pts[i].x, az = pts[i].z, dx = pts[i + 1].x - ax, dz = pts[i + 1].z - az;
            const float len2 = dx * dx + dz * dz;
            const float tt = len2 > 0 ? clampf(((x - ax) * dx + (z - az) * dz) / len2, 0.f, 1.f) : 0.f;
            const float qx = ax + dx * tt - x, qz = az + dz * tt - z, d = std::sqrt(qx * qx + qz * qz);
            if (d < dist) { dist = d; seg = i; t = tt; }
        }
        return dist < 1e8f;
    }
    float bedAt(unsigned seg, float t) const { return pts[seg].y + (pts[seg + 1].y - pts[seg].y) * t; }
    float levelAt(unsigned seg, float t) const { return level[seg] + (level[seg + 1] - level[seg]) * t; }
};

/// One stretch of a mine gallery that stands in water: the floor is lowered between s0 and s1 (arc length of the tunnel).
struct FloodRange { unsigned tunnel = 0; float s0 = 0, s1 = 0, depth = .45f; };

/// Everything one underground stream needs while it is built.
struct StreamBuild {
    River river;
    CaveStream stream;
    float springPoolR = 0, endPoolR = 0;
    Vec3 springWall{}, springDir{};
};

class Field {
public:
    Field(const CaveLevelParams& params, std::vector<Chamber>& c, std::vector<Tunnel>& t)
        : p(params), noise(params.seed * 2654435761u + 17u), ch(c), tu(t) {}
    const CaveLevelParams& p;
    math::Noise noise;
    std::vector<Chamber>& ch;
    std::vector<Tunnel>& tu;
    std::vector<const River*> rivers;
    std::vector<Niche> niches;
    std::vector<FloodRange> floods;   // flooded stretches of mine galleries (tunnel index in .tunnel)

    float bumps(float x, float z) const {
        return .1f * noise.perlin2(x * .55f + 11.f, z * .55f) + .045f * noise.perlin2(x * 2.3f, z * 2.3f + 7.f);
    }
    float chamberFloor(const Chamber& c, float x, float z) const {
        // Dips flatten the floor noise inside them, so the bowl holds water.
        float calm = 1.f;
        for (const Dip& dp : c.dips) {
            const float dx = x - dp.x, dz = z - dp.z, q = (dx * dx + dz * dz) / (dp.r * dp.r * 1.6f);
            if (q < 1.f) calm = std::min(calm, q);
        }
        float f = c.base + bumps(x, z) * calm;
        if (c.terrace) {
            const float d = (x - c.x) * c.tdx + (z - c.z) * c.tdz;
            // Ragged ledge edge: the step line wanders with noise.
            const float edge = c.toff + .6f * noise.perlin2(x * .35f + c.phase, z * .35f);
            f += c.th * smooth01(edge - .7f, edge + .7f, d);
        }
        for (const Dip& dp : c.dips) {
            const float dx = x - dp.x, dz = z - dp.z, q = (dx * dx + dz * dz) / (dp.r * dp.r);
            if (q < 1.f) f -= dp.depth * (1.f - q) * (1.f - q);
        }
        return f;
    }
    float wallNoise(Vec3 q) const {
        return .55f * noise.fbm3(q.x * .27f, q.y * .27f, q.z * .27f, 3) +
               .2f * noise.fbm3(q.x * 1.1f + 3.f, q.y * 1.1f, q.z * 1.1f, 2);
    }
    /// Broken rock (CaveLevelParams::rugged): below 0 the wall steps back, above 0 it sticks out a little.
    float ruggedness(Vec3 q) const {
        if (p.rugged <= 0) return 0;
        // The layers dip and wander, otherwise the ledges look like shelves.
        const float bed = q.y + .22f * q.x - .13f * q.z + 1.1f * noise.perlin2(q.x * .16f + 21.f, q.z * .16f);
        const float layer = std::floor(bed / .95f), in = bed / .95f - layer;
        // Every layer is a row of blocks of its own depth; the block borders are clefts.
        const auto blocks = [&](float size, float salt, float& edge) {
            const float gx = q.x / size + layer * .37f + salt, gz = q.z / size - layer * .61f;
            const int ix = static_cast<int>(std::floor(gx)), iz = static_cast<int>(std::floor(gz));
            float best = 9.f, second = 9.f, value = 0;
            for (int i = -1; i <= 1; ++i) for (int k = -1; k <= 1; ++k) {
                const unsigned h = cell(ix + i, iz + k, static_cast<int>(layer) + static_cast<int>(salt) * 31);
                const float px = static_cast<float>(ix + i) + static_cast<float>(h & 255u) / 255.f, pz = static_cast<float>(iz + k) + static_cast<float>((h >> 8) & 255u) / 255.f;
                const float d = std::hypot(px - gx, pz - gz);
                if (d < best) { second = best; best = d; value = static_cast<float>((h >> 16) & 255u) / 255.f; }
                else second = std::min(second, d);
            }
            edge = second - best;
            return value;
        };
        float edge = 1.f, fine = 1.f;
        const float big = blocks(2.1f, 3.f, edge), small = blocks(.95f, 9.f, fine);
        const float cleft = 1.f - smooth01(0.f, .22f, edge), joint = 1.f - smooth01(0.f, .16f, std::min(in, 1.f - in) * 1.4f);
        const float faults = std::fabs(noise.perlin3(q.x * .21f + 5.f, q.y * .07f, q.z * .21f)); // few, tall fissures
        const float fissure = 1.f - smooth01(0.f, .05f, faults);
        return p.rugged * (.3f - 1.25f * big - .4f * small - .45f * cleft - .3f * joint - .9f * fissure);
    }
    unsigned cell(int x, int z, int y) const {
        unsigned h = p.seed * 97u + static_cast<unsigned>(x) * 374761393u + static_cast<unsigned>(z) * 668265263u + static_cast<unsigned>(y) * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return h ^ (h >> 16);
    }
    /// Signed distance-like field of the cave void (negative inside the cave).
    /// `floorBlend` receives a smooth local floor height (for the cutaway).
    float cave(Vec3 q, float* floorBlend = nullptr) const {
        const float n3 = wallNoise(q), broken = ruggedness(q);
        float f = 1e9f, wsum = 0, fsum = 0;
        for (const Chamber& c : ch) {
            const float dx = q.x - c.x, dz = q.z - c.z, dh = std::sqrt(dx * dx + dz * dz);
            float d, fl = c.base;
            if (dh > c.R * 1.7f + 6.f) {
                d = dh - c.R * 1.3f;
            } else {
                const float ca = dm::cos(c.angle), sa = dm::sin(c.angle);
                const float qx = (dx * ca + dz * sa) / c.stretch, qz = (-dx * sa + dz * ca) * c.stretch;
                const float r = std::sqrt(qx * qx + qz * qz);
                const float ang = std::atan2(qz, qx);
                const float rr = c.R * (1.f + .24f * noise.perlin2(dm::cos(ang) * 1.4f + c.phase, dm::sin(ang) * 1.4f - c.phase));
                fl = chamberFloor(c, q.x, q.z);
                const float top = c.base + c.H * (1.f - .45f * std::min(1.f, (r / rr) * (r / rr)));
                d = std::max(std::max(r - rr + n3 * .8f + broken, fl - q.y), q.y - top + n3 * .6f);
            }
            const float w = std::exp(-std::max(0.f, dh - c.R) * .6f) + 1e-6f;
            wsum += w; fsum += w * fl;
            f = smin(f, d, 1.8f);
        }
        for (const Tunnel& t : tu) {
            float dist, s;
            t.nearest(q.x, q.z, dist, s);
            float d, fl = t.rampAt(s);
            if (dist > t.w + 6.f) {
                d = dist - t.w;
            } else {
                if (t.mine) {
                    // Mine gallery: straight walls, flat floor, flat ceiling, hardly any wall noise.
                    const float roof = fl + t.H;
                    for (const FloodRange& fr : floods)
                        if (&tu[fr.tunnel] == &t) fl -= fr.depth * smooth01(fr.s0 - .1f, fr.s0 + .9f, s) * (1.f - smooth01(fr.s1 - .9f, fr.s1 + .1f, s));
                    d = std::max(std::max(dist - t.w + n3 * .1f, fl - q.y), q.y - roof + n3 * .1f);
                } else {
                    const float wid = t.w * (1.f + .2f * noise.perlin2(s * .35f + t.phase, 3.3f));
                    fl += bumps(q.x, q.z);
                    d = std::max(std::max(dist - wid + n3 * .5f + broken * .6f, fl - q.y), q.y - (fl + t.H) + n3 * .45f);
                }
            }
            const float w = std::exp(-std::max(0.f, dist - t.w) * .6f) + 1e-6f;
            wsum += w; fsum += w * fl;
            f = smin(f, d, 1.4f);
        }
        for (const Niche& nc : niches) {
            const float rx = q.x - nc.x, rz = q.z - nc.z;
            if (std::fabs(rx) + std::fabs(rz) > nc.hl + nc.hd + 4.f) continue;
            const float along = rx * nc.tx + rz * nc.tz, across = -rx * nc.tz + rz * nc.tx;
            const float nd = std::max(std::max(std::fabs(along) - nc.hl, std::fabs(across) - nc.hd),
                                      std::max(nc.fy - q.y, q.y - (nc.fy + nc.h)));
            f = smin(f, nd + n3 * .1f, .25f);
        }
        for (const Chamber& c : ch)
            for (const Pillar& pl : c.pillars) {
                const float dx = q.x - pl.x, dz = q.z - pl.z;
                const float t = clampf((q.y - c.base) / std::max(1.f, c.H * .8f), 0.f, 1.f), u = std::fabs(2.f * t - 1.f);
                const float r = pl.waist + (pl.foot - pl.waist) * u * u;
                const float pd = std::sqrt(dx * dx + dz * dz) - r + n3 * .25f + broken * .3f;
                f = smax(f, -pd, .8f);
            }
        for (const River* river : rivers) {
            // Stream channel: a rounded trough below the floor, open upward to the floor.
            float dist, t;
            unsigned seg;
            if (river->nearest(q.x, q.z, dist, seg, t) && dist < river->w + 1.5f) {
                const float bed = river->bedAt(seg, t);
                const float wid = river->w * (1.f + .18f * noise.perlin2(q.x * .5f, q.z * .5f + 7.f));
                const float across = dist / wid;
                const float depthHere = bed + .3f * across * across;  // U-shaped cross section
                float cd = std::max(dist - wid, depthHere - q.y);
                cd = std::max(cd, q.y - (bed + 1.3f));
                f = smin(f, cd, .3f);
            }
        }
        if (floorBlend) *floorBlend = wsum > 0 ? fsum / wsum : 0.f;
        return f;
    }
    float capAt(float x, float z, float floorBlend) const {
        return floorBlend + p.cutawayHeight + .35f * noise.perlin2(x * .4f + 5.f, z * .4f);
    }
    /// Rock shell (negative inside the rock): around the void, under the cutaway.
    float solid(Vec3 q) const {
        float fb = 0;
        const float f = cave(q, &fb);
        const float thick = p.shellThickness * (1.f + .3f * noise.perlin2(q.x * .2f, q.z * .2f + 9.f));
        float s = std::max(-f, f - thick);
        if (p.cutawayHeight > 0) s = std::max(s, q.y - capAt(q.x, q.z, fb));
        // Skylight holes: a vertical cylinder cut through the rock above the chamber ceiling.
        for (const Chamber& c : ch)
            for (const Chimney& ch2 : c.chimneys) {
                const float dx = q.x - ch2.x, dz = q.z - ch2.z;
                const float wob = .12f * noise.perlin2(q.x * 1.3f + 4.f, q.y * .9f + q.z * 1.1f);
                const float g = std::max(std::sqrt(dx * dx + dz * dz) - ch2.r - wob, (c.base + c.H * .55f) - q.y);
                s = std::max(s, -g);
            }
        return s;
    }
    /// Highest floor surface below `guess + 1.6` (the field crosses from void to rock).
    float surfaceY(float x, float z, float guess) const {
        float y = guess + 1.6f;
        for (int i = 0; i < 20 && cave({x, y, z}) >= 0; ++i) y += .2f; // start inside the void
        float rock = y - 8.f;
        for (int i = 0; i < 80; ++i) {
            const float ny = y - .1f;
            if (cave({x, ny, z}) >= 0) { rock = ny; break; }
            y = ny;
        }
        float lo = rock, hi = y; // lo in rock, hi in the void
        for (int i = 0; i < 10; ++i) {
            const float mid = (lo + hi) * .5f;
            if (cave({x, mid, z}) >= 0) lo = mid; else hi = mid;
        }
        return (lo + hi) * .5f;
    }
};

// ------------------------------------------------------------------ small meshes
// ------------------------------------------------------------------ props
struct Disc { float x, z, r; };
std::vector<int> kindsFor(Era era, int role) {
    // role 0: floor lights, 1: containers, 2: tools
    using MK = MedievalPropKind;
    using AK = AntiquePropKind;
    using OK = ModernPropKind;
    auto I = [](auto k) { return static_cast<int>(k); };
    if (era == Era::Antique) {
        if (role == 0) return {I(AK::TripodBrazier), I(AK::Candelabrum)};
        if (role == 1) return {I(AK::Amphora), I(AK::Pithos), I(AK::Basket), I(AK::Arca), I(AK::Hydria), I(AK::Krater)};
        return {I(AK::Hoe), I(AK::Dolabra)};
    }
    if (era == Era::Modern) {
        if (role == 0) return {I(OK::WorkLight)};
        if (role == 1) return {I(OK::OilDrum), I(OK::Jerrycan), I(OK::CardboardBox), I(OK::Toolbox), I(OK::PlasticCrate)};
        return {I(OK::ClawHammer), I(OK::Wrench), I(OK::Wheelbarrow)};
    }
    if (role == 0) return {I(MK::Brazier), I(MK::Lantern), I(MK::PricketStand)};
    if (role == 1) return {I(MK::Barrel), I(MK::Crate), I(MK::Sack), I(MK::Chest), I(MK::Bucket), I(MK::Cauldron)};
    return {I(MK::Shovel), I(MK::Pitchfork), I(MK::Scythe)};
}
bool validParams(const CaveLevelParams& p) {
    if (!inRange(p.crystals, 0, 1) || !inRange(p.mushrooms, 0, 1) || !inRange(p.drips, 0, 1) || !inRange(p.fog, 0, 1)) return false;
    if (!inRange(p.atmosphere, 0, 1) || !inRange(p.lightShafts, 0, 1) || !inRange(p.dust, 0, 1) || !inRange(p.caustics, 0, 1) || !inRange(p.detail, 0, 1)) return false;
    if (!inRange(p.mineShare, 0, 1) || !inRange(p.timberSpacing, 1.5f, 4.f) || !inRange(p.carts, 0, 1) || !inRange(p.mineStorage, 0, 1) || !inRange(p.collapse, 0, 1)) return false;
    if (p.streamCount < 0 || p.streamCount > 4 || !inRange(p.lakes, 0, 1) || !inRange(p.lakeSize, .5f, 2.f) || !inRange(p.flooded, 0, 1) || !inRange(p.bridges, 0, 1)) return false;
    if (p.greatHalls < 0 || p.greatHalls > 4 || p.greatHalls >= p.chamberCount || !inRange(p.greatRadius, 14.f, 24.f) || !inRange(p.rugged, 0, 1)) return false;
    const bool era = p.era == Era::Medieval || p.era == Era::Antique || p.era == Era::Modern;
    return era && p.chamberCount >= 2 && p.chamberCount <= 32 && p.loops >= 0 && p.loops <= 16 &&
           inRange(p.spacing, 10, 40) && inRange(p.minRadius, 2.5f, 12) && inRange(p.maxRadius, p.minRadius, 14) &&
           inRange(p.heightVariation, 0, 6) && inRange(p.terraceChance, 0, 1) && inRange(p.wetness, 0, 1) &&
           inRange(p.stoneDensity, 0, 2) && (p.cutawayHeight == 0.f || inRange(p.cutawayHeight, 2, 10)) &&
           inRange(p.voxelSize, .15f, 1) && inRange(p.shellThickness, .8f, 4) &&
           p.spacing >= 2.f * p.maxRadius * .8f;
}
/// Removes connected pieces with fewer triangles than `least`; the vertices stay where they are.
void dropSplinters(MeshData& mesh, std::size_t least) {
    std::vector<unsigned> parent(mesh.vertexCount());
    for (unsigned i = 0; i < parent.size(); ++i) parent[i] = i;
    const auto root = [&](unsigned i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3)
        for (int k = 1; k < 3; ++k) parent[root(mesh.indices[t + static_cast<std::size_t>(k)])] = root(mesh.indices[t]);
    std::vector<std::size_t> count(parent.size(), 0);
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) ++count[root(mesh.indices[t])];
    std::vector<std::uint32_t> kept;
    kept.reserve(mesh.indices.size());
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3)
        if (count[root(mesh.indices[t])] >= least) kept.insert(kept.end(), {mesh.indices[t], mesh.indices[t + 1], mesh.indices[t + 2]});
    mesh.indices = std::move(kept);
}
} // namespace

const char* caveChamberTypeName(CaveChamberType type) {
    switch (type) {
    case CaveChamberType::Entrance: return "entrance";
    case CaveChamberType::Exit: return "exit";
    case CaveChamberType::Grotto: return "grotto";
    case CaveChamberType::Hall: return "hall";
    case CaveChamberType::Pool: return "pool";
    }
    return nullptr;
}

bool generateCaveLevel(const CaveLevelParams& pIn, CaveLevel& result, std::string* error) {
    if (!validParams(pIn)) return fail(error, "Invalid cave parameters (era, counts, sizes or resolution)");
    // The master dial `atmosphere` only raises the single settings, never lowers them.
    CaveLevelParams p = pIn;
    p.lightShafts = std::max(p.lightShafts, .6f * p.atmosphere);
    p.dust = std::max(p.dust, p.atmosphere);
    p.caustics = std::max(p.caustics, p.atmosphere);
    p.drips = std::max(p.drips, .8f * p.atmosphere);
    p.fog = std::max(p.fog, .7f * p.atmosphere);
    p.detail = std::max(p.detail, .5f * p.atmosphere);
    Rng rng(p.seed);
    std::vector<Chamber> ch;
    std::vector<Tunnel> tu;

    // ---- chamber graph: scatter around existing chambers, tree + loops
    auto addTunnel = [&](unsigned a, unsigned b) {
        Tunnel t;
        t.a = a; t.b = b;
        const Chamber &A = ch[a], &B = ch[b];
        const float dx = B.x - A.x, dz = B.z - A.z, len = std::sqrt(dx * dx + dz * dz);
        const float bend = rng.range(-.22f, .22f) * len;
        t.px[0] = A.x; t.pz[0] = A.z; t.px[2] = B.x; t.pz[2] = B.z;
        t.px[1] = (A.x + B.x) * .5f - dz / len * bend; t.pz[1] = (A.z + B.z) * .5f + dx / len * bend;
        for (int i = 0; i < 2; ++i) t.seg[i] = std::hypot(t.px[i + 1] - t.px[i], t.pz[i + 1] - t.pz[i]);
        t.L = t.seg[0] + t.seg[1];
        t.s0 = A.R * .75f; t.s1 = t.L - B.R * .75f;
        t.hA = A.base; t.hB = B.base;
        t.w = rng.range(1.3f, 1.8f); t.H = rng.range(3.1f, 3.6f); t.phase = rng.range(0, 50);
        const auto id = static_cast<unsigned>(tu.size());
        tu.push_back(t);
        ch[a].tunnels.push_back(id); ch[b].tunnels.push_back(id);
    };
    {
        Chamber c0;
        c0.R = rng.range(p.minRadius, p.maxRadius);
        ch.push_back(c0);
    }
    // Great halls are spread over the order of growth, so that small chambers branch off them.
    const auto greatAt = [&](int i) {
        for (int k = 0; k < p.greatHalls; ++k) if (i == 1 + k * (p.chamberCount - 1) / p.greatHalls) return true;
        return false;
    };
    for (int i = 1; i < p.chamberCount; ++i) {
        bool placed = false;
        const bool great = greatAt(i);
        for (int attempt = 0; attempt < (p.greatHalls ? 600 : 120) && !placed; ++attempt) {
            const unsigned parent = static_cast<unsigned>(rng.index(ch.size()));
            const float ang = rng.range(0, kTwoPi);
            float dist = p.spacing * rng.range(.85f, 1.3f);
            Chamber c;
            c.R = rng.range(p.minRadius, p.maxRadius);
            c.great = great;
            if (great) c.R = p.greatRadius * rng.range(.85f, 1.1f);
            if (great || ch[parent].great) dist = std::max(dist, (ch[parent].R + c.R) * 1.05f + rng.range(5.f, 10.f));
            c.x = ch[parent].x + dm::cos(ang) * dist; c.z = ch[parent].z + dm::sin(ang) * dist;
            bool ok = true;
            for (const Chamber& o : ch) ok = ok && std::hypot(o.x - c.x, o.z - c.z) >= o.R + c.R + 3.f;
            // Keep clear of existing tunnels.
            for (const Tunnel& t : tu) {
                float d, s;
                t.nearest(c.x, c.z, d, s);
                ok = ok && d >= c.R + t.w + 2.f;
            }
            if (!ok) continue;
            const float run = dist - (ch[parent].R + c.R) * .75f;
            const float maxStep = std::min(p.heightVariation, .3f * run);
            c.base = ch[parent].base + std::trunc(rng.range(-1, 1) * maxStep * 4.f) / 4.f;
            ch.push_back(c);
            addTunnel(parent, static_cast<unsigned>(ch.size() - 1));
            placed = true;
        }
        if (!placed) return fail(error, "No chamber placement remains");
    }
    {
        std::vector<std::pair<unsigned, unsigned>> cand;
        for (unsigned a = 0; a < ch.size(); ++a) for (unsigned b = a + 1; b < ch.size(); ++b) {
            const float d = std::hypot(ch[a].x - ch[b].x, ch[a].z - ch[b].z);
            if (d > p.spacing * 1.7f) continue;
            const bool linked = std::any_of(tu.begin(), tu.end(), [&](const Tunnel& t) {
                return (t.a == a && t.b == b) || (t.a == b && t.b == a);
            });
            if (linked) continue;
            const float stepAB = std::fabs(ch[a].base - ch[b].base);
            if (stepAB > .3f * (d - (ch[a].R + ch[b].R) * .75f) || stepAB > p.heightVariation + 1e-4f) continue;
            bool clear = true;
            for (unsigned k = 0; k < ch.size(); ++k) {
                if (k == a || k == b) continue;
                const float dx = ch[b].x - ch[a].x, dz = ch[b].z - ch[a].z;
                const float t = clampf(((ch[k].x - ch[a].x) * dx + (ch[k].z - ch[a].z) * dz) / (dx * dx + dz * dz), 0.f, 1.f);
                clear = clear && std::hypot(ch[a].x + dx * t - ch[k].x, ch[a].z + dz * t - ch[k].z) > ch[k].R + 3.f;
            }
            if (clear) cand.push_back({a, b});
        }
        for (int n = 0; n < p.loops && !cand.empty(); ++n) {
            const auto i = rng.index(cand.size());
            addTunnel(cand[i].first, cand[i].second);
            cand[i] = cand.back();
            cand.pop_back();
        }
    }
    // ---- depth, roles
    unsigned exitId = 0;
    {
        std::vector<int> depth(ch.size(), -1);
        std::queue<unsigned> q;
        q.push(0); depth[0] = 0;
        while (!q.empty()) {
            const unsigned id = q.front(); q.pop();
            const auto& c = ch[id];
            if (depth[id] > depth[exitId] || (depth[id] == depth[exitId] && c.base < ch[exitId].base)) exitId = id;
            for (unsigned t : c.tunnels) {
                const unsigned nb = tu[t].a == id ? tu[t].b : tu[t].a;
                if (depth[nb] < 0) { depth[nb] = depth[id] + 1; q.push(nb); }
            }
        }
        int pools = 0;
        for (unsigned i = 0; i < ch.size(); ++i) {
            auto& c = ch[i];
            c.depth = depth[i];
            if (i == 0) c.type = CaveChamberType::Entrance;
            else if (i == exitId) c.type = CaveChamberType::Exit;
            else if (c.great || c.R >= p.minRadius + (p.maxRadius - p.minRadius) * .65f) c.type = CaveChamberType::Hall;
            else if (p.wetness > 0 && pools < 1 + static_cast<int>(p.wetness * 1.5f) && rng.unit() < .35f + .4f * p.wetness) { c.type = CaveChamberType::Pool; ++pools; }
            else c.type = CaveChamberType::Grotto;
        }
    }
    // ---- chamber details
    auto tunnelDirs = [&](const Chamber& c, unsigned id) {
        std::vector<std::pair<float, float>> dirs;
        for (unsigned t : c.tunnels) {
            const Tunnel& T = tu[t];
            const bool fromA = T.a == id;
            const float tx = fromA ? T.px[1] - T.px[0] : T.px[1] - T.px[2], tz = fromA ? T.pz[1] - T.pz[0] : T.pz[1] - T.pz[2];
            const float l = std::hypot(tx, tz);
            dirs.push_back({tx / l, tz / l});
        }
        return dirs;
    };
    for (unsigned id = 0; id < ch.size(); ++id) {
        Chamber& c = ch[id];
        c.H = rng.range(4.5f, 7.5f) + (c.type == CaveChamberType::Hall ? 1.5f : 0.f);
        c.angle = rng.range(0, kPi);
        c.stretch = rng.range(.8f, 1.25f);
        c.phase = rng.range(0, 40);
        const auto dirs = tunnelDirs(c, id);
        auto offLane = [&](float x, float z, float half) {
            for (const auto& d : dirs) {
                const float rx = x - c.x, rz = z - c.z, along = rx * d.first + rz * d.second;
                const float across = std::fabs(-rx * d.second + rz * d.first);
                if (along > 0 && across < half) return false;
            }
            return true;
        };
        // Ledge on the side away from all tunnel mouths.
        if (rng.unit() < p.terraceChance) {
            float best = -2;
            for (int k = 0; k < 12; ++k) {
                const float a = kTwoPi * static_cast<float>(k) / 12.f, dx = dm::cos(a), dz = dm::sin(a);
                float worst = 1;
                for (const auto& d : dirs) worst = std::min(worst, -(d.first * dx + d.second * dz));
                if (worst > best) { best = worst; c.tdx = dx; c.tdz = dz; }
            }
            const float height = rng.range(.8f, 1.6f);
            const float off = c.R * rng.range(.15f, .4f);
            if (best > -.2f) { c.terrace = true; c.th = height; c.toff = off; }
        }
        // Hollows for puddles (a deep pool in pool chambers).
        if (c.type == CaveChamberType::Pool) {
            const float a = rng.range(0, kTwoPi);
            Dip d{c.x + dm::cos(a) * c.R * .35f, c.z + dm::sin(a) * c.R * .35f, c.R * .55f, rng.range(.7f, 1.1f)};
            if (!c.terrace || (d.x - c.x) * c.tdx + (d.z - c.z) * c.tdz < c.toff - d.r - .5f) c.dips.push_back(d);
            else c.dips.push_back({c.x - c.tdx * c.R * .3f, c.z - c.tdz * c.R * .3f, c.R * .5f, .8f});
        }
        const int dips = c.great ? static_cast<int>(p.wetness * 6.f) : static_cast<int>(p.wetness * c.R * c.R / 9.f + .5f);
        for (int k = 0; k < dips; ++k) {
            const float a = rng.range(0, kTwoPi), r = c.R * std::sqrt(rng.unit()) * .65f;
            Dip d{c.x + dm::cos(a) * r, c.z + dm::sin(a) * r, rng.range(.8f, 1.7f), rng.range(.3f, .5f)};
            if (c.terrace && std::fabs((d.x - c.x) * c.tdx + (d.z - c.z) * c.tdz - c.toff) < d.r + 1.4f) continue;
            bool overlap = false;
            for (const Dip& o : c.dips) overlap = overlap || std::hypot(o.x - d.x, o.z - d.z) < o.r + d.r;
            if (!overlap) c.dips.push_back(d);
        }
        // Grown rock pillars (stalagmite + stalactite fused).
        if (p.formations) {
            const int n = c.great ? 5 + static_cast<int>(rng.unit() * 5.f) : c.type == CaveChamberType::Hall ? 1 + static_cast<int>(rng.unit() * 2.5f) : (rng.unit() < .3f ? 1 : 0);
            for (int k = 0; k < n; ++k) {
                const float a = rng.range(0, kTwoPi), r = c.R * rng.range(.3f, c.great ? .8f : .55f), thick = c.great ? 1.7f : 1.f;
                const Pillar pl{c.x + dm::cos(a) * r, c.z + dm::sin(a) * r, rng.range(.35f, .6f) * thick, rng.range(.9f, 1.4f) * thick};
                bool ok = offLane(pl.x, pl.z, 2.4f);
                for (const Dip& d : c.dips) ok = ok && std::hypot(d.x - pl.x, d.z - pl.z) > d.r + pl.foot;
                for (const Pillar& o : c.pillars) ok = ok && std::hypot(o.x - pl.x, o.z - pl.z) > o.foot + pl.foot + 1.f;
                if (ok) c.pillars.push_back(pl);
            }
        }
    }

    // ---- Lakes: a wide, deep hollow with a shallow shore in some of the bigger chambers (own random stream).
    if (p.lakes > 0) {
        Rng lr(p.seed * 7211u + 43u);
        int great = 0;
        for (Chamber& c : ch) {
            const bool chosen = c.R >= 4.5f && lr.unit() < p.lakes;
            if (c.R < 4.5f || (c.great ? great++ % 2 != 0 : !chosen)) continue;
            // The lake must fit into the chamber and leave the lanes through the center walkable.
            const float widest = std::min(clampf(p.lakeSize * c.R * .5f, 2.2f, c.great ? 12.f : 6.f), (c.R * .95f - .3f) / 1.6f - .05f);
            if (widest < 1.8f || widest * .6f + .3f > c.R * .95f - widest) continue;
            const int attempts = c.great ? 240 : 40;
            for (int attempt = 0; attempt < attempts; ++attempt) {
                // In a vast hall with many tunnels the lake shrinks until it finds room.
                const float r = c.great ? widest * (1.f - .6f * static_cast<float>(attempt) / static_cast<float>(attempts)) : widest;
                const float offMin = r * .6f + .3f, offMax = c.R * .95f - r;
                const float a = lr.range(0, kTwoPi), off = lr.range(offMin, offMax);
                const float x = c.x + dm::cos(a) * off, z = c.z + dm::sin(a) * off;
                if (c.terrace && std::fabs((x - c.x) * c.tdx + (z - c.z) * c.tdz - c.toff) < r + 1.4f) continue;
                bool ok = true;
                for (const Tunnel& t : tu) {
                    float dist, s;
                    t.nearest(x, z, dist, s);
                    ok = ok && dist > r * .6f + .3f;
                }
                if (!ok) continue;
                std::vector<Dip> keep;
                for (const Dip& o : c.dips) if (std::hypot(o.x - x, o.z - z) >= o.r + r) keep.push_back(o);
                c.dips.swap(keep);
                std::vector<Pillar> pk;
                for (const Pillar& pl : c.pillars) if (std::hypot(pl.x - x, pl.z - z) >= pl.foot + r) pk.push_back(pl);
                c.pillars.swap(pk);
                Dip lake{x, z, r, lr.range(1.1f, 1.5f)};
                lake.lake = true;
                c.dips.push_back(lake);
                break;
            }
        }
    }

    // ---- Atmosphere: extra dripstone columns and skylight holes. Own random streams and
    //      nothing happens when `detail` / `lightShafts` are 0, so older seeds stay the same.
    if (p.detail > 0 || p.lightShafts > 0) {
        for (unsigned id = 0; id < ch.size(); ++id) {
            Chamber& c = ch[id];
            const auto dirs = tunnelDirs(c, id);
            auto offLane = [&](float x, float z, float half) {
                for (const auto& dd : dirs) {
                    const float rx = x - c.x, rz = z - c.z, along = rx * dd.first + rz * dd.second;
                    const float across = std::fabs(-rx * dd.second + rz * dd.first);
                    if (along > 0 && across < half) return false;
                }
                return true;
            };
            if (p.detail > 0 && p.formations) {
                Rng er(p.seed * 4231u + id * 131u + 9u);
                const int want = static_cast<int>(p.detail * (c.type == CaveChamberType::Hall ? 2.6f : 1.3f) + er.unit());
                for (int k = 0; k < want; ++k)
                    for (int attempt = 0; attempt < 8; ++attempt) {
                        const float a = er.range(0, kTwoPi), r = c.R * er.range(.25f, .6f);
                        const Pillar pl{c.x + dm::cos(a) * r, c.z + dm::sin(a) * r, er.range(.3f, .5f), er.range(.8f, 1.2f)};
                        bool ok = offLane(pl.x, pl.z, 2.4f);
                        for (const Dip& dp : c.dips) ok = ok && std::hypot(dp.x - pl.x, dp.z - pl.z) > dp.r + pl.foot;
                        for (const Pillar& o : c.pillars) ok = ok && std::hypot(o.x - pl.x, o.z - pl.z) > o.foot + pl.foot + 1.f;
                        if (!ok) continue;
                        c.pillars.push_back(pl);
                        break;
                    }
            }
            if (p.lightShafts > 0 && p.cutawayHeight == 0.f) {
                Rng lr(p.seed * 7727u + id * 53u + 3u);
                if (lr.unit() >= p.lightShafts) continue;
                for (int attempt = 0; attempt < 10; ++attempt) {
                    const float a = lr.range(0, kTwoPi), r = c.R * lr.range(0, .45f);
                    const float rad = std::max(lr.range(.6f, 1.1f), p.voxelSize * 2.2f);
                    const float x = c.x + dm::cos(a) * r, z = c.z + dm::sin(a) * r;
                    bool ok = true;
                    for (const Pillar& pl : c.pillars) ok = ok && std::hypot(pl.x - x, pl.z - z) > pl.foot + rad + .4f;
                    if (!ok) continue;
                    c.chimneys.push_back({x, z, rad});
                    break;
                }
            }
        }
    }

    // ---- mines: choose the galleries and their storage niches (own random stream; nothing happens with mineShare 0)
    std::vector<NicheInfo> nicheInfo;
    if (p.mineShare > 0) {
        Rng mr(p.seed * 8821u + 7u);
        int count = 0;
        for (Tunnel& t : tu)
            if (mr.unit() < p.mineShare) { t.mine = true; ++count; }
        if (!count && p.mineShare >= .3f) {
            std::size_t best = 0;
            for (std::size_t i = 1; i < tu.size(); ++i) if (tu[i].L > tu[best].L) best = i;
            tu[best].mine = true;
        }
        for (std::size_t ti = 0; ti < tu.size(); ++ti) {
            Tunnel& t = tu[ti];
            if (!t.mine) continue;
            t.w = mr.range(1.7f, 2.0f);
            t.H = mr.range(2.5f, 2.8f);
            if (p.mineStorage <= 0 || t.s1 - t.s0 < 8.f) continue;
            const int want = std::min(3, static_cast<int>(p.mineStorage * (t.L / 9.f) + mr.unit()));
            for (int k = 0; k < want; ++k)
                for (int attempt = 0; attempt < 8; ++attempt) {
                    const float s = mr.range(t.s0 + 3.f, t.s1 - 3.f), side = mr.unit() < .5f ? -1.f : 1.f;
                    const Vec3 q = t.pointAt(s), q2 = t.pointAt(std::min(t.L, s + .3f)), q1 = t.pointAt(std::max(0.f, s - .3f));
                    const Vec3 tan = safeNormalize(Vec3{q2.x - q1.x, 0, q2.z - q1.z}, {1, 0, 0});
                    Niche g;
                    g.hl = mr.range(1.1f, 1.6f);
                    g.hd = mr.range(1.1f, 1.5f);
                    const float off = t.w + g.hd - .3f;
                    g.x = q.x - tan.z * side * off;
                    g.z = q.z + tan.x * side * off;
                    g.tx = tan.x; g.tz = tan.z;
                    g.fy = t.rampAt(s);
                    bool ok = true;
                    for (std::size_t o = 0; o < tu.size() && ok; ++o) {
                        if (o == ti) continue;
                        float dist, so;
                        tu[o].nearest(g.x, g.z, dist, so);
                        ok = dist > tu[o].w + g.hl + 1.5f;
                    }
                    for (const Chamber& c : ch) ok = ok && std::hypot(c.x - g.x, c.z - g.z) > c.R * 1.5f + g.hl + 1.f;
                    for (const NicheInfo& n : nicheInfo) ok = ok && std::hypot(n.g.x - g.x, n.g.z - g.z) > n.g.hl + g.hl + 1.5f;
                    if (!ok) continue;
                    nicheInfo.push_back({g, static_cast<unsigned>(ti), side, s});
                    break;
                }
        }
    }

    // ---- field and volume
    Field field(p, ch, tu);
    for (const NicheInfo& n : nicheInfo) field.niches.push_back(n.g);
    // ---- flooded stretches of the galleries (own random stream; nothing happens with flooded 0)
    if (p.flooded > 0) {
        Rng fl(p.seed * 5009u + 23u);
        for (unsigned t = 0; t < tu.size(); ++t) {
            if (!tu[t].mine || tu[t].s1 - tu[t].s0 < 4.f || fl.unit() >= p.flooded) continue;
            const float span = tu[t].s1 - tu[t].s0;
            const float len = clampf(span * fl.range(.4f, .75f), 3.f, span - 1.f);
            const float s0 = tu[t].s0 + .5f + fl.unit() * (span - 1.f - len);
            field.floods.push_back({t, s0, s0 + len, fl.range(.35f, .5f)});
        }
    }

    // ---- underground stream (PA-3d): chain of chambers going down, polyline
    //      through the tunnels (kept to one side), bed below the floor that never
    //      rises downstream, plunge pool under a waterfall and an end pool.
    std::deque<StreamBuild> builds;   // stable addresses: the field keeps pointers to the channels
    std::vector<char> streamUsed(ch.size(), 0);
    const int streamTarget = std::max(p.streamCount, p.river ? 1 : 0);
    for (int si = 0; si < streamTarget; ++si) {
        Rng rr(p.seed * 6151u + 29u + static_cast<unsigned>(si) * 7919u);
        std::vector<unsigned> chain;
        float bestScore = -1;
        for (unsigned start = 0; start < ch.size(); ++start) {
            if (streamUsed[start]) continue;
            std::vector<unsigned> c{start};
            std::vector<char> seen(streamUsed);
            seen[start] = 1;
            unsigned cur = start;
            while (c.size() < 6) {
                int next = -1;
                float lowest = 1e9f;
                for (unsigned t : ch[cur].tunnels) {
                    const unsigned nb = tu[t].a == cur ? tu[t].b : tu[t].a;
                    if (seen[nb] || ch[nb].base > ch[cur].base + 1e-3f) continue;
                    if (ch[nb].base < lowest) { lowest = ch[nb].base; next = static_cast<int>(nb); }
                }
                if (next < 0) break;
                c.push_back(static_cast<unsigned>(next));
                seen[static_cast<std::size_t>(next)] = 1;
                cur = static_cast<unsigned>(next);
            }
            const float score = static_cast<float>(c.size()) + .4f * (ch[start].base - ch[c.back()].base);
            if (c.size() >= 2 && score > bestScore) { bestScore = score; chain = c; }
        }
        auto tunnelBetween = [&](unsigned a, unsigned b) {
            for (unsigned t : ch[a].tunnels) if (tu[t].a == b || tu[t].b == b) return static_cast<int>(t);
            return -1;
        };
        if (chain.size() < 2) break;   // no further free run of chambers for another stream
        {
            for (unsigned id : chain) streamUsed[id] = 1;
            builds.emplace_back();
            StreamBuild& sbd = builds.back();
            River& river = sbd.river;
            CaveStream& stream = sbd.stream;
            float& springPoolR = sbd.springPoolR;
            float& endPoolR = sbd.endPoolR;
            Vec3& springWall = sbd.springWall;
            Vec3& springDir = sbd.springDir;
            river.w = rr.range(.5f, .65f);
            // Spring: on the wall of the first chamber, away from its outgoing tunnel.
            const Chamber& c0 = ch[chain[0]];
            const Tunnel& T0 = tu[static_cast<std::size_t>(tunnelBetween(chain[0], chain[1]))];
            Vec3 toward = T0.a == chain[0] ? Vec3{T0.px[1] - T0.px[0], 0, T0.pz[1] - T0.pz[0]} : Vec3{T0.px[1] - T0.px[2], 0, T0.pz[1] - T0.pz[2]};
            toward = safeNormalize(toward, {1, 0, 0});
            const float turn = rr.range(-.7f, .7f);
            springDir = {-(toward.x * dm::cos(turn) - toward.z * dm::sin(turn)), 0, -(toward.x * dm::sin(turn) + toward.z * dm::cos(turn))};
            float wallR = c0.R;
            for (float r = 1.f; r < c0.R * 2.2f; r += .15f) {
                if (field.cave({c0.x + springDir.x * r, c0.base + 1.2f, c0.z + springDir.z * r}) > -.25f) { wallR = r; break; }
            }
            springPoolR = rr.range(.85f, 1.1f);
            springWall = {c0.x + springDir.x * wallR, c0.base, c0.z + springDir.z * wallR};
            const Vec3 p0{c0.x + springDir.x * (wallR - springPoolR - .35f), c0.base, c0.z + springDir.z * (wallR - springPoolR - .35f)};
            // Raw polyline with a floor-height guess per point.
            std::vector<Vec3> raw{p0, {c0.x, c0.base, c0.z}};
            for (std::size_t k = 0; k + 1 < chain.size(); ++k) {
                const unsigned a = chain[k], b = chain[k + 1];
                const Tunnel& T = tu[static_cast<std::size_t>(tunnelBetween(a, b))];
                const float side = rr.unit() < .5f ? -1.f : 1.f;
                const int n = std::max(4, static_cast<int>(T.L / .5f));
                for (int i = 1; i <= n; ++i) {
                    const float sA = T.L * static_cast<float>(i) / static_cast<float>(n);
                    const float sT = T.a == a ? sA : T.L - sA;
                    const Vec3 q = T.pointAt(sT);
                    const Vec3 q2 = T.pointAt(std::min(T.L, sT + .3f)), q1 = T.pointAt(std::max(0.f, sT - .3f));
                    const Vec3 tan = safeNormalize(Vec3{q2.x - q1.x, 0, q2.z - q1.z}, {1, 0, 0});
                    const Vec3 perp{-tan.z, 0, tan.x};
                    const float inT = smooth01(T.s0 - .5f, T.s0 + 1.5f, sT) * (1.f - smooth01(T.s1 - 1.5f, T.s1 + .5f, sT));
                    raw.push_back(q + perp * (side * .58f * T.w * inT));
                }
            }
            // End pool: the deepest existing hollow of the last chamber, else a new one.
            Chamber& cl = ch[chain.back()];
            int poolDip = -1;
            for (std::size_t i = 0; i < cl.dips.size(); ++i)
                if (cl.dips[i].depth >= .6f && (poolDip < 0 || cl.dips[i].r > cl.dips[static_cast<std::size_t>(poolDip)].r)) poolDip = static_cast<int>(i);
            if (poolDip < 0) {
                const float a = rr.range(0, kTwoPi);
                Vec3 d{dm::cos(a), 0, dm::sin(a)};
                if (cl.terrace && d.x * cl.tdx + d.z * cl.tdz > 0) d = d * -1.f;
                cl.dips.push_back({cl.x + d.x * cl.R * .3f, cl.z + d.z * cl.R * .3f, rr.range(1.6f, 2.1f), rr.range(1.f, 1.25f), true});
                poolDip = static_cast<int>(cl.dips.size() - 1);
            }
            cl.dips[static_cast<std::size_t>(poolDip)].river = true;
            endPoolR = cl.dips[static_cast<std::size_t>(poolDip)].r;
            raw.push_back({cl.dips[static_cast<std::size_t>(poolDip)].x, cl.base, cl.dips[static_cast<std::size_t>(poolDip)].z});
            // Meander inside the chambers (continuous offset field), then resample at .35 m.
            for (std::size_t i = 1; i + 1 < raw.size(); ++i) {
                float inside = 0;
                for (unsigned id : chain) {
                    const float d = std::hypot(raw[i].x - ch[id].x, raw[i].z - ch[id].z);
                    inside = std::max(inside, (1.f - smooth01(ch[id].R * .5f, ch[id].R * .95f, d)) * ch[id].R * .22f);
                }
                raw[i].x += inside * field.noise.perlin2(raw[i].x * .13f + 3.f, raw[i].z * .13f);
                raw[i].z += inside * field.noise.perlin2(raw[i].x * .13f, raw[i].z * .13f - 8.f);
            }
            std::vector<Vec3> pts;
            pts.push_back(raw[0]);
            float carry = 0;
            for (std::size_t i = 0; i + 1 < raw.size(); ++i) {
                const Vec3 a = raw[i], b = raw[i + 1];
                const float len = std::hypot(b.x - a.x, b.z - a.z);
                float s = .35f - carry;
                while (s <= len) {
                    const float t = s / std::max(len, 1e-4f);
                    pts.push_back(a + (b - a) * t);
                    s += .35f;
                }
                carry = len - (s - .35f);
            }
            if (std::hypot(pts.back().x - raw.back().x, pts.back().z - raw.back().z) > .05f) pts.push_back(raw.back());
            // Other hollows and pillars must not sit in the channel.
            river.pts = pts;
            river.level.assign(pts.size(), 0.f);
            river.index();
            for (unsigned id : chain) {
                Chamber& c = ch[id];
                std::vector<Dip> keep;
                for (const Dip& dp : c.dips) {
                    float dist, t;
                    unsigned seg;
                    if (!dp.river && river.nearest(dp.x, dp.z, dist, seg, t) && dist < dp.r + river.w + .5f) continue;
                    keep.push_back(dp);
                }
                c.dips.swap(keep);
                std::vector<Pillar> pk;
                for (const Pillar& pl : c.pillars) {
                    float dist, t;
                    unsigned seg;
                    if (river.nearest(pl.x, pl.z, dist, seg, t) && dist < pl.foot + river.w + .7f) continue;
                    pk.push_back(pl);
                }
                c.pillars.swap(pk);
            }
            // Bed: floor (before the pools are dug) minus depth, never rising downstream.
            // Floor before the pools are dug (the end hollow is switched off while sampling).
            std::vector<float> floorY(pts.size());
            Dip& endDip = cl.dips[static_cast<std::size_t>(std::find_if(cl.dips.begin(), cl.dips.end(), [](const Dip& x) { return x.river; }) - cl.dips.begin())];
            const float endDepth = endDip.depth;
            endDip.depth = 0;
            for (std::size_t i = 0; i < pts.size(); ++i) floorY[i] = field.surfaceY(pts[i].x, pts[i].z, pts[i].y);
            endDip.depth = endDepth;
            ch[chain[0]].dips.push_back({p0.x, p0.z, springPoolR, rr.range(.7f, .9f), true});
            for (std::size_t i = 0; i < pts.size(); ++i) {
                const float want = floorY[i] - .42f;
                const float ds = i ? std::hypot(pts[i].x - pts[i - 1].x, pts[i].z - pts[i - 1].z) : 0.f;
                pts[i].y = i ? std::min(pts[i - 1].y - .006f * ds, want) : want;
                river.level[i] = pts[i].y + .24f;
            }
            river.pts = pts;
            river.index();
            field.rivers.push_back(&river);
            stream.chambers = chain;
        }
    }
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    auto grow = [&](float x, float y, float z, float pad) {
        lo = {std::min(lo.x, x - pad), std::min(lo.y, y - pad), std::min(lo.z, z - pad)};
        hi = {std::max(hi.x, x + pad), std::max(hi.y, y + pad), std::max(hi.z, z + pad)};
    };
    const float pad = p.shellThickness * 1.4f + 2.f;
    for (const Chamber& c : ch) {
        const float reach = c.R * 1.45f / std::min(c.stretch, 1.f / c.stretch) * .9f + pad;
        grow(c.x, c.base - 1.6f, c.z, reach);
        grow(c.x, c.base + (p.cutawayHeight > 0 ? std::min(c.H, p.cutawayHeight + 2.f) : c.H + 1.f), c.z, pad);
    }
    for (const Tunnel& t : tu) for (int i = 0; i < 3; ++i) grow(t.px[i], t.hA, t.pz[i], t.w * 1.5f + pad);
    lo.y = std::min(lo.y, std::min_element(ch.begin(), ch.end(), [](const Chamber& a, const Chamber& b) { return a.base < b.base; })->base - 1.6f - pad);
    const int nx = static_cast<int>(std::ceil((hi.x - lo.x) / p.voxelSize)) + 1;
    const int ny = static_cast<int>(std::ceil((hi.y - lo.y) / p.voxelSize)) + 1;
    const int nz = static_cast<int>(std::ceil((hi.z - lo.z) / p.voxelSize)) + 1;
    if (static_cast<double>(nx) * ny * nz > 16e6) return fail(error, "Cave volume too large for the voxel size");
    hi = {lo.x + (nx - 1) * p.voxelSize, lo.y + (ny - 1) * p.voxelSize, lo.z + (nz - 1) * p.voxelSize};
    const VolumeGrid grid = sampleFieldAdaptive([&](const Vec3& q) { return field.solid(q); }, lo, hi, nx, ny, nz, 4, 2.5f);
    MeshData raw = marchingCubes(grid, 0.f);
    if (p.rugged > 0) dropSplinters(raw, 600); // clefts cut loose crumbs off the outer shell

    CaveLevel d;
    // ---- puddles (need the measured floor)
    for (unsigned id = 0; id < ch.size(); ++id) {
        const Chamber& c = ch[id];
        for (const Dip& dp : c.dips) {
            const float bottom = field.surfaceY(dp.x, dp.z, field.chamberFloor(c, dp.x, dp.z));
            if (dp.river && !builds.empty()) {
                float level = builds.front().river.level.front(), best = 1e9f;
                for (const StreamBuild& sb : builds) {
                    float dist, t;
                    unsigned seg;
                    if (sb.river.nearest(dp.x, dp.z, dist, seg, t) && dist < best) { best = dist; level = sb.river.levelAt(seg, t); }
                }
                if (level > bottom + .05f) d.puddles.push_back({{dp.x, level, dp.z}, dp.r, level - bottom, id, dp.lake});
                continue;
            }
            float rim = 1e9f;
            for (int k = 0; k < 16; ++k) {
                const float a = kTwoPi * static_cast<float>(k) / 16.f;
                const float x = dp.x + dm::cos(a) * dp.r * 1.12f, z = dp.z + dm::sin(a) * dp.r * 1.12f;
                rim = std::min(rim, field.surfaceY(x, z, field.chamberFloor(c, x, z)));
            }
            const float level = std::min(bottom + dp.depth * (dp.lake ? .85f : .6f), rim - .03f);
            if (level < bottom + .04f) continue;
            d.puddles.push_back({{dp.x, level, dp.z}, dp.r, level - bottom, id, dp.lake});
        }
    }
    auto nearPuddle = [&](Vec3 q, float& wet) {
        wet = 0;
        for (const auto& pd : d.puddles) {
            const float dist = std::hypot(q.x - pd.center.x, q.z - pd.center.z);
            if (std::fabs(q.y - pd.center.y) < 1.5f) wet = std::max(wet, 1.f - smooth01(pd.radius * .6f, pd.radius * 1.9f, dist));
        }
        for (const StreamBuild& sb : builds) {
            float dist, t;
            unsigned seg;
            if (sb.river.nearest(q.x, q.z, dist, seg, t) && std::fabs(q.y - sb.river.levelAt(seg, t)) < 1.2f)
                wet = std::max(wet, 1.f - smooth01(sb.river.w * .9f, sb.river.w * 2.8f, dist));
        }
    };

    // ---- rock shading and floor/wall split
    {
        const std::size_t nv = raw.vertexCount();
        std::vector<Vec3> color(nv);
        std::vector<char> top(nv, 0);
        const Vec3 limestone{.47f, .43f, .38f}, dark{.31f, .29f, .27f}, iron{.5f, .36f, .26f};
        for (std::size_t i = 0; i < nv; ++i) {
            const float* v = &raw.vertices[i * MeshData::kFloatsPerVertex];
            const Vec3 q{v[0], v[1], v[2]};
            Vec3 n{v[3], v[4], v[5]};
            const float nl = fuhgl::math::length(n);
            n = nl > 1e-6f ? n / nl : Vec3{0, 1, 0};
            float fb = 0;
            const float f = field.cave(q, &fb);
            const float band = dm::sin(q.y * 2.6f + 1.6f * field.noise.perlin3(q.x * .2f, q.y * .2f, q.z * .2f));
            Vec3 c = mix3(limestone, dark, .5f + .5f * band);
            c = mix3(c, iron, clampf(field.noise.perlin3(q.x * .15f + 4.f, q.y * .3f, q.z * .15f) * 1.4f, 0.f, .55f));
            c = c * (.9f + .2f * field.noise.perlin3(q.x * 1.7f, q.y * 1.7f, q.z * 1.7f));
            if (p.cutawayHeight > 0 && q.y > field.capAt(q.x, q.z, fb) - .12f && n.y > .3f) {
                top[i] = 1;
                c = Vec3{.25f, .24f, .23f} * (.9f + .15f * field.noise.perlin2(q.x * .8f, q.z * .8f));
            } else if (f > p.shellThickness * .5f) {
                c = c * .62f; // outer shell
            } else {
                // Crevice occlusion: how open is the void along the normal.
                const float open = -field.cave(q + n * .5f);
                const float ao = clampf(.35f + open * 1.3f, .35f, 1.f);
                float wet = 0;
                nearPuddle(q, wet);
                const float damp = clampf(.25f + .6f * p.wetness, 0.f, 1.f);
                if (n.y > .55f) {
                    // Wet floor: darker, cooler, algae near water.
                    c = mul(c, Vec3{.86f, .9f, .95f}) * (1.f - .45f * damp);
                    const float moss = clampf(field.noise.perlin2(q.x * .7f, q.z * .7f + 3.f) * 2.f + wet, 0.f, 1.f) * (.3f + .7f * wet);
                    c = mix3(c, Vec3{.2f, .27f, .16f}, moss * .55f * damp);
                    c = c * (1.f - .35f * wet);
                } else {
                    // Damp streaks running down the walls; moss near the floor.
                    const float streak = field.noise.perlin2(q.x * 2.2f + q.z * .3f, q.z * 2.2f - q.x * .3f);
                    if (streak > .15f) c = mix3(c, mul(c, Vec3{.6f, .65f, .62f}), clampf((streak - .15f) * 3.f, 0.f, 1.f) * damp);
                    const float low = 1.f - smooth01(.0f, 1.2f, q.y - fb);
                    c = mix3(c, Vec3{.22f, .28f, .17f}, low * .35f * damp * clampf(.5f + field.noise.perlin3(q.x, q.y, q.z), 0.f, 1.f));
                }
                c = c * ao;
            }
            color[i] = c;
        }
        // Split: upward, inner, non-cut faces are floor; everything else rock.
        std::vector<int> mapF(nv, -1), mapR(nv, -1);
        for (std::size_t t = 0; t < raw.indices.size(); t += 3) {
            const unsigned a = raw.indices[t], b = raw.indices[t + 1], c3 = raw.indices[t + 2];
            const float* va = &raw.vertices[a * MeshData::kFloatsPerVertex];
            const float* vb = &raw.vertices[b * MeshData::kFloatsPerVertex];
            const float* vc = &raw.vertices[c3 * MeshData::kFloatsPerVertex];
            const float ny3 = va[4] + vb[4] + vc[4];
            const bool isFloor = ny3 > 3.f * .55f && !top[a] && !top[b] && !top[c3];
            MeshData& out = isFloor ? d.floor : d.rock;
            auto& map = isFloor ? mapF : mapR;
            for (unsigned idx : {a, b, c3}) {
                if (map[idx] < 0) {
                    map[idx] = static_cast<int>(out.vertexCount());
                    const float* v = &raw.vertices[idx * MeshData::kFloatsPerVertex];
                    out.vertices.insert(out.vertices.end(), v, v + MeshData::kFloatsPerVertex);
                    float* w = &out.vertices[out.vertices.size() - MeshData::kFloatsPerVertex];
                    w[6] = color[idx].x; w[7] = color[idx].y; w[8] = color[idx].z;
                }
                out.indices.push_back(static_cast<unsigned>(map[idx]));
            }
        }
    }

    // ---- water surfaces
    for (const auto& pd : d.puddles) {
        MeshOut o{&d.water};
        const int segs = 24;
        const Vec3 col{.15f, .23f, .25f};
        const unsigned center = o.vertex(pd.center, {0, 1, 0}, col * .8f, .5f, .5f);
        const unsigned base = static_cast<unsigned>(d.water.vertexCount());
        for (int k = 0; k < segs; ++k) {
            const float a = kTwoPi * static_cast<float>(k) / segs;
            const float r = pd.radius * (1.02f + .1f * field.noise.perlin2(dm::cos(a) * 1.3f + pd.center.x, dm::sin(a) * 1.3f + pd.center.z));
            o.vertex({pd.center.x + dm::cos(a) * r, pd.center.y, pd.center.z + dm::sin(a) * r}, {0, 1, 0}, col, .5f + .5f * dm::cos(a), .5f + .5f * dm::sin(a));
        }
        // CCW seen from above: (center, k+1, k) with angle increasing towards +z.
        for (int k = 0; k < segs; ++k)
            d.water.indices.insert(d.water.indices.end(), {center, base + static_cast<unsigned>((k + 1) % segs), base + static_cast<unsigned>(k)});
    }

    // ---- stream ribbon, waterfall, foam rings
    int streamIndex = 0;
    for (StreamBuild& sbd : builds) {
        River& river = sbd.river;
        CaveStream& stream = sbd.stream;
        const float springPoolR = sbd.springPoolR, endPoolR = sbd.endPoolR;
        const Vec3 springWall = sbd.springWall, springDir = sbd.springDir;
        Rng fr(p.seed * 4099u + 7u + static_cast<unsigned>(streamIndex++) * 6269u);
        const std::vector<Vec3>& P = river.pts;
        const Vec3 p0{P.front().x, river.level.front(), P.front().z}, pe{P.back().x, river.level.back(), P.back().z};
        MeshOut o{&d.flow};
        const Vec3 up{0, 1, 0};
        float arc = 0;
        int prev = -1;  // first vertex of the previous cross section
        for (std::size_t i = 0; i < P.size(); ++i) {
            if (i) arc += std::hypot(P[i].x - P[i - 1].x, P[i].z - P[i - 1].z);
            const bool inPool = std::hypot(P[i].x - p0.x, P[i].z - p0.z) < springPoolR * .8f ||
                                std::hypot(P[i].x - pe.x, P[i].z - pe.z) < endPoolR * .8f;
            if (inPool) { prev = -1; continue; }
            const std::size_t a = i ? i - 1 : i, b = i + 1 < P.size() ? i + 1 : i;
            const Vec3 tan = safeNormalize(Vec3{P[b].x - P[a].x, 0, P[b].z - P[a].z}, {1, 0, 0});
            const Vec3 side{-tan.z, 0, tan.x};
            const float run = std::max(.1f, std::hypot(P[b].x - P[a].x, P[b].z - P[a].z));
            const float slope = (river.level[a] - river.level[b]) / run;
            const float foam = smooth01(.1f, .3f, slope) * .8f;
            const float half = river.w * .92f * (1.f + .1f * field.noise.perlin2(P[i].x * .7f, P[i].z * .7f));
            const Vec3 c{P[i].x, river.level[i] + .01f, P[i].z};
            const Vec3 n = safeNormalize(up + tan * slope);
            const unsigned first = static_cast<unsigned>(d.flow.vertexCount());
            for (int k = 0; k < 3; ++k) {
                const float u = static_cast<float>(k) * .5f;
                const Vec3 q = c + side * ((u * 2.f - 1.f) * half);
                const float streak = smooth01(-.1f, .45f, field.noise.perlin2(q.x * 5.f + arc * 1.3f, q.z * 5.f - arc * .7f));
                Vec3 col = mix3(Vec3{.09f, .16f, .18f}, Vec3{.16f, .26f, .28f}, k == 1 ? 0.f : .7f);
                col = mix3(col, Vec3{.72f, .8f, .82f}, clampf(foam * streak + (k == 1 ? 0.f : .05f), 0, .75f));
                o.vertex(q, n, col, u, arc * .5f);
            }
            if (prev >= 0) {
                const unsigned q0 = static_cast<unsigned>(prev);
                // CCW from above: side points to the left of the flow direction.
                for (unsigned k = 0; k < 2; ++k) o.quad(q0 + k, q0 + k + 1, first + k + 1, first + k);
            }
            prev = static_cast<int>(first);
        }
        // Waterfall sheet from the spring down into the plunge pool.
        float fallH = fr.range(2.2f, 3.4f);
        if (p.cutawayHeight > 0) fallH = std::min(fallH, p.cutawayHeight - .25f);
        const float topY = p0.y + fallH;
        Vec3 wallTop{springWall.x, topY, springWall.z};
        for (float r = -1.5f; r < 5.f; r += .05f) {
            const Vec3 q = Vec3{springWall.x, topY, springWall.z} + springDir * r;
            if (field.cave(q) > -.02f) { wallTop = q; break; }
        }
        const Vec3 side{-springDir.z, 0, springDir.x};
        const int rows = 14;
        const float baseDist = std::hypot(wallTop.x - p0.x, wallTop.z - p0.z);
        for (int face = 0; face < 2; ++face) {
            const unsigned first = static_cast<unsigned>(d.flow.vertexCount());
            for (int r = 0; r <= rows; ++r) {
                const float t = static_cast<float>(r) / rows;
                const float out = .1f + std::min(baseDist - .25f, .25f + .5f * t * t);
                const Vec3 c = Vec3{wallTop.x, topY + (p0.y - topY) * t, wallTop.z} - springDir * out;
                const float half = .22f + .32f * t;
                const Vec3 n = safeNormalize(springDir * -1.f + up * .25f) * (face ? -1.f : 1.f);
                for (int k = 0; k < 4; ++k) {
                    const float u = static_cast<float>(k) / 3.f;
                    const Vec3 q = c + side * ((u * 2.f - 1.f) * half);
                    const float streak = .5f + .5f * field.noise.perlin2(u * 7.f, t * 2.f + 3.f);
                    const float foam = clampf(.45f + .45f * streak + .4f * (1.f - smooth01(.0f, .25f, t)) + .5f * smooth01(.8f, 1.f, t), 0, 1);
                    o.vertex(q - n * (face ? .004f : 0.f), n, mix3(Vec3{.32f, .45f, .5f}, Vec3{.82f, .9f, .92f}, foam), u, t * fallH);
                }
            }
            for (int r = 0; r < rows; ++r)
                for (unsigned k = 0; k < 3; ++k) {
                    const unsigned a0 = first + static_cast<unsigned>(r) * 4 + k, b0 = a0 + 4;
                    if (face == 0) o.quad(a0, b0, b0 + 1, a0 + 1); else o.quad(a0, a0 + 1, b0 + 1, b0);
                }
        }
        // Foam rings where the fall hits the pool and where the stream enters the end pool.
        auto ring = [&](Vec3 c, float r0, float r1) {
            const unsigned first = static_cast<unsigned>(d.flow.vertexCount());
            const int segs = 20;
            for (int k = 0; k < segs; ++k) {
                const float a = kTwoPi * static_cast<float>(k) / segs, j = .85f + .3f * fr.unit();
                o.vertex(c + Vec3{dm::cos(a) * r0 * j, .012f, dm::sin(a) * r0 * j}, up, Vec3{.8f, .86f, .88f});
                o.vertex(c + Vec3{dm::cos(a) * r1 * j, .008f, dm::sin(a) * r1 * j}, up, Vec3{.3f, .42f, .45f});
            }
            for (int k = 0; k < segs; ++k) {
                const unsigned a0 = first + static_cast<unsigned>(2 * k), a1 = first + static_cast<unsigned>(2 * ((k + 1) % segs));
                o.quad(a0, a1, a1 + 1, a0 + 1);
            }
        };
        const Vec3 impact = Vec3{wallTop.x, p0.y, wallTop.z} - springDir * std::min(baseDist - .25f, .85f);
        ring(impact, .15f, .7f);
        Vec3 entry = pe;
        for (std::size_t i = 0; i < P.size(); ++i)
            if (std::hypot(P[i].x - pe.x, P[i].z - pe.z) < endPoolR * .75f) { entry = {P[i].x, pe.y, P[i].z}; break; }
        ring(entry, .12f, .45f);
        // Stream record.
        for (std::size_t i = 0; i < P.size(); ++i) {
            stream.path.push_back({P[i].x, river.level[i], P[i].z});
            stream.width.push_back(2.f * river.w * .92f);
        }
        stream.springTop = wallTop - springDir * .1f;
        stream.springFoot = p0;
        stream.mouth = pe;
        stream.fallHeight = topY - p0.y;
        d.streams.push_back(stream);
    }

    // ---- stones, formations
    std::vector<std::vector<Disc>> occupied(ch.size());
    std::vector<Vec3> ico2, ico1;
    std::vector<unsigned> tri2, tri1;
    icosphere(2, ico2, tri2);
    icosphere(1, ico1, tri1);
    auto lanesClear = [&](const Chamber& c, unsigned id, float x, float z, float r) {
        for (unsigned t : c.tunnels) {
            const Tunnel& T = tu[t];
            float dist, s;
            T.nearest(x, z, dist, s);
            const float fromCenter = T.a == id ? s : T.L - s;
            if (fromCenter > c.R * .3f && dist < T.w * .8f + r) return false;
        }
        return true;
    };
    auto dry = [&](float x, float z, float r) {
        for (const auto& pd : d.puddles) if (std::hypot(x - pd.center.x, z - pd.center.z) < pd.radius * .9f + r) return false;
        for (const StreamBuild& sb : builds) {
            float dist, t;
            unsigned seg;
            if (sb.river.nearest(x, z, dist, seg, t) && dist < sb.river.w * 1.35f + r) return false;
        }
        return true;
    };
    auto vacant = [&](unsigned id, float x, float z, float r) {
        for (const Disc& o : occupied[id]) if (std::hypot(o.x - x, o.z - z) < o.r + r) return false;
        for (const Pillar& pl : ch[id].pillars) if (std::hypot(pl.x - x, pl.z - z) < pl.foot + r + .2f) return false;
        return true;
    };
    for (unsigned id = 0; id < ch.size(); ++id) {
        const Chamber& c = ch[id];
        Rng sr(p.seed * 7919u + id * 104729u + 3u);
        // Boulders: half-buried, flattened, slick.
        const int boulders = static_cast<int>(p.stoneDensity * c.R * c.R / 6.f);
        for (int k = 0; k < boulders; ++k) {
            const float a = sr.range(0, kTwoPi), r = c.R * std::sqrt(sr.unit()) * .85f;
            const float x = c.x + dm::cos(a) * r, z = c.z + dm::sin(a) * r;
            const float rad = sr.range(.25f, .75f), flat = sr.range(.55f, .85f), yaw = sr.range(0, kTwoPi), ph = sr.range(0, 30);
            if (!lanesClear(c, id, x, z, rad) || !vacant(id, x, z, rad)) continue;
            const float y = field.surfaceY(x, z, field.chamberFloor(c, x, z));
            if (field.cave({x, y + 1.2f, z}) > -.3f) continue; // squeezed against a wall
            std::vector<Vec3> pos(ico2.size());
            for (std::size_t i = 0; i < ico2.size(); ++i) {
                const Vec3 u = ico2[i];
                const float disp = 1.f + .22f * field.noise.perlin3(u.x * 1.6f + ph, u.y * 1.6f, u.z * 1.6f) +
                                   .06f * field.noise.perlin3(u.x * 5.f, u.y * 5.f + ph, u.z * 5.f);
                pos[i] = rotYaw(Vec3{u.x * rad * disp, u.y * rad * disp * flat, u.z * rad * disp * 1.1f}, yaw) + Vec3{x, y - rad * flat * .3f, z};
            }
            const float tone = sr.range(.8f, 1.15f);
            appendSmooth(d.stones, pos, tri2, [&](Vec3 q, Vec3 n) {
                Vec3 col = Vec3{.24f, .23f, .22f} * tone;
                if (n.y > .5f) col = mix3(col, Vec3{.16f, .24f, .12f}, clampf(field.noise.perlin3(q.x * 3.f, q.y * 3.f, q.z * 3.f) + .2f, 0.f, 1.f) * .6f * p.wetness);
                return col * (.75f + .25f * smooth01(y - .1f, y + .4f, q.y));
            });
            occupied[id].push_back({x, z, rad * 1.1f});
        }
        // Pebbles: scattered, also in the water.
        const int pebbles = static_cast<int>(p.stoneDensity * c.R * 3.f);
        for (int k = 0; k < pebbles; ++k) {
            const float a = sr.range(0, kTwoPi), r = c.R * std::sqrt(sr.unit()) * .9f;
            const float x = c.x + dm::cos(a) * r, z = c.z + dm::sin(a) * r;
            const float rad = sr.range(.05f, .14f), yaw = sr.range(0, kTwoPi);
            if (!vacant(id, x, z, rad)) continue;
            const float y = field.surfaceY(x, z, field.chamberFloor(c, x, z));
            if (field.cave({x, y + .6f, z}) > -.1f) continue;
            std::vector<Vec3> pos(ico1.size());
            for (std::size_t i = 0; i < ico1.size(); ++i)
                pos[i] = rotYaw(Vec3{ico1[i].x * rad * 1.3f, ico1[i].y * rad * .6f, ico1[i].z * rad}, yaw) + Vec3{x, y, z};
            const float tone = sr.range(.7f, 1.3f);
            appendSmooth(d.stones, pos, tri1, [&](Vec3, Vec3) { return Vec3{.3f, .28f, .26f} * tone; });
        }
        // Atmosphere: scree heaps against the walls (own random stream, only with `detail`).
        if (p.detail > 0) {
            Rng sc(p.seed * 5413u + id * 211u + 21u);
            const int heaps = static_cast<int>(p.detail * (1.5f + c.R * .35f) + sc.unit());
            for (int k = 0; k < heaps; ++k) {
                const float a = sc.range(0, kTwoPi), r = c.R * sc.range(.7f, .95f);
                const float hx = c.x + dm::cos(a) * r, hz = c.z + dm::sin(a) * r, hr = sc.range(.7f, 1.2f);
                if (!lanesClear(c, id, hx, hz, hr) || !vacant(id, hx, hz, hr) || !dry(hx, hz, hr)) continue;
                const int n = 7 + static_cast<int>(sc.unit() * 8.f);
                bool any = false;
                for (int j = 0; j < n; ++j) {
                    const float an = sc.range(0, kTwoPi), rr = hr * std::sqrt(sc.unit());
                    const float x = hx + dm::cos(an) * rr, z = hz + dm::sin(an) * rr;
                    const float rad = sc.range(.07f, .22f) * (1.f - .5f * rr / hr), yaw = sc.range(0, kTwoPi), tone = sc.range(.75f, 1.2f);
                    const float y = field.surfaceY(x, z, field.chamberFloor(c, x, z)) + (1.f - rr / hr) * .3f;
                    if (field.cave({x, y + .3f, z}) > -.05f) continue;
                    std::vector<Vec3> pos(ico1.size());
                    for (std::size_t i = 0; i < ico1.size(); ++i)
                        pos[i] = rotYaw(Vec3{ico1[i].x * rad * 1.25f, ico1[i].y * rad * .75f, ico1[i].z * rad}, yaw) + Vec3{x, y, z};
                    appendSmooth(d.stones, pos, tri1, [&](Vec3, Vec3) { return Vec3{.27f, .25f, .23f} * tone; });
                    any = true;
                }
                if (any) occupied[id].push_back({hx, hz, hr});
            }
        }
        if (!p.formations) continue;
        // Stalagmites near the walls (sometimes in clusters); stalactites with a ceiling.
        const int mites = static_cast<int>((c.type == CaveChamberType::Hall ? 7.f : 4.f) * (.5f + .5f * p.stoneDensity));
        for (int k = 0; k < mites; ++k) {
            const float a = sr.range(0, kTwoPi), r = c.R * sr.range(.6f, .85f);
            const float cluster = sr.unit();
            const int n = cluster < .35f ? 3 : 1;
            for (int j = 0; j < n; ++j) {
                const float x = c.x + dm::cos(a) * r + (j ? sr.range(-.6f, .6f) : 0.f), z = c.z + dm::sin(a) * r + (j ? sr.range(-.6f, .6f) : 0.f);
                const float h = sr.range(.5f, 2.1f) * (j ? .55f : 1.f), rb = h * sr.range(.16f, .24f) + .06f;
                const float lean = sr.range(-.08f, .08f), lean2 = sr.range(-.08f, .08f), ph = sr.range(0, 30);
                if (!lanesClear(c, id, x, z, rb) || !vacant(id, x, z, rb) || !dry(x, z, rb)) continue;
                const float y = field.surfaceY(x, z, field.chamberFloor(c, x, z));
                if (field.cave({x, y + h, z}) > -.1f) continue; // would grow into the wall
                const int rings = 7, segs = 9;
                std::vector<Vec3> pos;
                std::vector<unsigned> tri;
                for (int ri = 0; ri < rings; ++ri) {
                    const float t = static_cast<float>(ri) / (rings - 1);
                    const float rr = rb * (1.f - t) * (1.f - .35f * t) * (1.f + .25f * dm::sin(t * 9.f + ph)) + .01f;
                    for (int si = 0; si < segs; ++si) {
                        const float an = kTwoPi * static_cast<float>(si) / segs;
                        const float wob = 1.f + .15f * field.noise.perlin2(an + ph, t * 3.f);
                        pos.push_back({x + dm::cos(an) * rr * wob + lean * h * t, y - .12f + h * t, z + dm::sin(an) * rr * wob + lean2 * h * t});
                    }
                }
                pos.push_back({x + lean * h, y - .12f + h + .04f, z + lean2 * h});
                const auto tip = static_cast<unsigned>(pos.size() - 1);
                for (int ri = 0; ri + 1 < rings; ++ri)
                    for (int si = 0; si < segs; ++si) {
                        const unsigned a0 = static_cast<unsigned>(ri * segs + si), a1 = static_cast<unsigned>(ri * segs + (si + 1) % segs);
                        const unsigned b0 = a0 + segs, b1 = a1 + segs;
                        tri.insert(tri.end(), {a0, b0, a1, a1, b0, b1});
                    }
                for (int si = 0; si < segs; ++si) {
                    const unsigned a0 = static_cast<unsigned>((rings - 1) * segs + si), a1 = static_cast<unsigned>((rings - 1) * segs + (si + 1) % segs);
                    tri.insert(tri.end(), {a0, tip, a1});
                }
                appendSmooth(d.formations, pos, tri, [&](Vec3 q, Vec3) {
                    const float t = clampf((q.y - y) / h, 0.f, 1.f);
                    return mix3(Vec3{.42f, .38f, .32f}, Vec3{.68f, .63f, .54f}, t) * (.9f + .1f * dm::sin(q.y * 14.f));
                });
                occupied[id].push_back({x, z, rb + .05f});
                if (p.cutawayHeight == 0.f && sr.unit() < .6f) {
                    // Matching stalactite above it.
                    float yc = y + h + .2f;
                    for (int s = 0; s < 60 && field.cave({x, yc, z}) < 0; ++s) yc += .15f;
                    const float hl = std::min(h * .8f, (yc - y - h) * .45f);
                    if (hl > .25f) {
                        std::vector<Vec3> pp;
                        std::vector<unsigned> tt;
                        const float rt = hl * .18f + .05f;
                        for (int ri = 0; ri < 5; ++ri) {
                            const float t = static_cast<float>(ri) / 4.f;
                            for (int si = 0; si < segs; ++si) {
                                const float an = kTwoPi * static_cast<float>(si) / segs;
                                const float rr = rt * (1.f - t) + .008f;
                                pp.push_back({x + dm::cos(an) * rr, yc + .15f - (hl + .15f) * t, z + dm::sin(an) * rr});
                            }
                        }
                        pp.push_back({x, yc - hl - .03f, z});
                        const auto tp = static_cast<unsigned>(pp.size() - 1);
                        for (int ri = 0; ri < 4; ++ri)
                            for (int si = 0; si < segs; ++si) {
                                const unsigned a0 = static_cast<unsigned>(ri * segs + si), a1 = static_cast<unsigned>(ri * segs + (si + 1) % segs);
                                tt.insert(tt.end(), {a0, a1, a0 + segs, a1, a1 + segs, a0 + segs});
                            }
                        for (int si = 0; si < segs; ++si) {
                            const unsigned a0 = static_cast<unsigned>(4 * segs + si), a1 = static_cast<unsigned>(4 * segs + (si + 1) % segs);
                            tt.insert(tt.end(), {a0, a1, tp});
                        }
                        appendSmooth(d.formations, pp, tt, [&](Vec3, Vec3) { return Vec3{.6f, .56f, .48f}; });
                    }
                }
            }
        }
    }

    // ---- crystal grottos and glowing fungi (PA-3d)
    {
        Rng cr(p.seed * 2903u + 61u);
        std::vector<int> kind(ch.size(), 0);  // 1 crystal, 2 fungal
        for (unsigned id = 1; id < ch.size(); ++id) {
            const float r = cr.unit();
            if (r < p.crystals * .7f) kind[id] = 1;
            else if (r < p.crystals * .7f + p.mushrooms * .7f) kind[id] = 2;
        }
        auto ensure = [&](int k, float amount) {
            if (amount < .3f || std::count(kind.begin(), kind.end(), k)) return;
            int best = -1;
            for (unsigned id = 1; id < ch.size(); ++id)
                if (kind[id] == 0 && (best < 0 || ch[id].R > ch[static_cast<std::size_t>(best)].R)) best = static_cast<int>(id);
            if (best >= 0) kind[static_cast<std::size_t>(best)] = k;
        };
        ensure(1, p.crystals);
        ensure(2, p.mushrooms);
        static const Vec3 crystalPalette[] = {{.62f, .36f, .95f}, {.35f, .85f, .95f}, {.35f, .95f, .55f}, {.95f, .45f, .7f}};
        static const Vec3 fungusPalette[] = {{.3f, .95f, .85f}, {.7f, .45f, 1.f}, {1.f, .65f, .25f}};
        const Vec3 up{0, 1, 0};
        for (unsigned id = 0; id < ch.size(); ++id) {
            if (!kind[id]) continue;
            const Chamber& c = ch[id];
            if (kind[id] == 1) {
                d.crystalChambers.push_back(id);
                const Vec3 tint = crystalPalette[cr.index(4)];
                // Wall spots of this chamber within the visible band.
                const float yTop = c.base + (p.cutawayHeight > 0 ? std::min(2.5f, p.cutawayHeight - .3f) : c.H);
                std::vector<std::pair<Vec3, Vec3>> spots;
                for (std::size_t i = 0; i < d.rock.vertexCount(); i += 3) {
                    const float* v = &d.rock.vertices[i * MeshData::kFloatsPerVertex];
                    const Vec3 q{v[0], v[1], v[2]}, n = safeNormalize({v[3], v[4], v[5]});
                    if (std::hypot(q.x - c.x, q.z - c.z) > c.R * 1.4f || q.y < c.base - .3f || q.y > yTop || n.y > .7f) continue;
                    if (field.cave(q + n * .4f) > -.15f) continue;  // must face into this void
                    spots.push_back({q, n});
                }
                const int clusters = std::min(static_cast<int>(spots.size()), 6 + static_cast<int>(c.R * 1.8f));
                int lights = 0;
                for (int k = 0; k < clusters; ++k) {
                    const auto& sp = spots[cr.index(spots.size())];
                    const int n = 4 + static_cast<int>(cr.unit() * 9);
                    for (int j = 0; j < n; ++j) {
                        const Vec3 axis = safeNormalize(sp.second + cr.onSphere() * .55f + up * .25f);
                        const float L = (j == 0 ? cr.range(.7f, 1.4f) : cr.range(.2f, .8f)) * (c.type == CaveChamberType::Hall ? 1.4f : 1.f);
                        const float rad = L * cr.range(.09f, .14f);
                        const Vec3 base = sp.first + cr.onSphere() * .12f - axis * .08f;
                        Vec3 u = safeNormalize(fuhgl::math::cross(axis, std::fabs(axis.y) < .9f ? up : Vec3{1, 0, 0}));
                        const Vec3 w = fuhgl::math::cross(axis, u);
                        const float rot = cr.range(0, kTwoPi);
                        Vec3 ringB[6], ringS[6];
                        for (int e = 0; e < 6; ++e) {
                            const float a = rot + kTwoPi * static_cast<float>(e) / 6.f;
                            const Vec3 dir = u * dm::cos(a) + w * dm::sin(a);
                            ringB[e] = base + dir * rad;
                            ringS[e] = base + axis * (L * .72f) + dir * (rad * 1.05f);
                        }
                        const Vec3 tip = base + axis * L;
                        const Vec3 cBase = tint * .3f, cMid = tint * .95f, cTip = mix3(tint, {1, 1, 1}, .65f);
                        MeshOut o{&d.crystals};
                        for (int e = 0; e < 6; ++e) {
                            const int e1 = (e + 1) % 6;
                            const Vec3 fn = safeNormalize(fuhgl::math::cross(ringS[e] - ringB[e], ringB[e1] - ringB[e]) * -1.f);
                            const unsigned a0 = o.vertex(ringB[e], fn, cBase), a1 = o.vertex(ringB[e1], fn, cBase);
                            const unsigned b1 = o.vertex(ringS[e1], fn, cMid), b0 = o.vertex(ringS[e], fn, cMid);
                            o.quad(a0, a1, b1, b0);
                            const Vec3 tn = safeNormalize(fuhgl::math::cross(ringS[e1] - ringS[e], tip - ringS[e]));
                            const unsigned t0 = o.vertex(ringS[e], tn, cMid), t1 = o.vertex(ringS[e1], tn, cMid), t2 = o.vertex(tip, tn, cTip);
                            o.tri(t0, t1, t2);
                        }
                    }
                    if (sp.first.y < c.base + .4f) occupied[id].push_back({sp.first.x, sp.first.z, .5f});
                    if (lights < 4 && cr.unit() < .55f) {
                        DungeonLevelLight l;
                        l.position = sp.first + sp.second * .6f + up * .2f;
                        l.color = tint; l.intensity = .9f; l.radius = 3.4f; l.flicker = false; l.room = id;
                        d.lights.push_back(l);
                        ++lights;
                    }
                }
            } else {
                d.fungalChambers.push_back(id);
                const Vec3 glow = fungusPalette[cr.index(3)];
                auto mushroom = [&](Vec3 at, float h, float lean, float yaw) {
                    const float stemR = h * .07f + .008f, capR = h * cr.range(.38f, .6f), capH = capR * cr.range(.35f, .6f);
                    const Vec3 dir{dm::cos(yaw), 0, dm::sin(yaw)};
                    std::vector<Vec3> path;
                    std::vector<float> radius;
                    std::vector<Vec3> cols;
                    for (int k = 0; k <= 4; ++k) {
                        const float t = static_cast<float>(k) / 4.f;
                        path.push_back(at + up * (h * t - .03f) + dir * (lean * h * t * t));
                        radius.push_back(stemR * (1.2f - .35f * t));
                        cols.push_back(mix3(Vec3{.55f, .52f, .45f}, Vec3{.8f, .78f, .7f}, t));
                    }
                    appendTube(d.fungi, path, radius, cols, 8, false, false);
                    const Vec3 top = path.back();
                    std::vector<Vec3> pos;
                    std::vector<unsigned> tri;
                    const int rings = 6, segs = 14;
                    const float ph = cr.range(0, 20);
                    for (int r = 0; r <= rings; ++r) {
                        const float phi = (static_cast<float>(r) / rings) * 1.75f;  // 0 = top .. ~100 deg
                        for (int sgi = 0; sgi < segs; ++sgi) {
                            const float a = kTwoPi * static_cast<float>(sgi) / segs;
                            const float wob = 1.f + .06f * dm::sin(a * 3.f + ph);
                            pos.push_back(top + Vec3{dm::cos(a) * dm::sin(phi) * capR * wob, capH * dm::cos(phi) - capH * .25f, dm::sin(a) * dm::sin(phi) * capR * wob});
                        }
                    }
                    pos.push_back(top + up * (capH * .75f));
                    const auto apex = static_cast<unsigned>(pos.size() - 1);
                    pos.push_back(top - up * (capH * .2f));  // gill center under the cap
                    const auto under = static_cast<unsigned>(pos.size() - 1);
                    for (int r = 0; r < rings; ++r)
                        for (int sgi = 0; sgi < segs; ++sgi) {
                            const unsigned a0 = static_cast<unsigned>(r * segs + sgi), a1 = static_cast<unsigned>(r * segs + (sgi + 1) % segs);
                            tri.insert(tri.end(), {a0, a1, a0 + segs, a1, a1 + segs, a0 + segs});
                        }
                    for (int sgi = 0; sgi < segs; ++sgi) {
                        const unsigned a1 = static_cast<unsigned>((sgi + 1) % segs), a0 = static_cast<unsigned>(sgi);
                        tri.insert(tri.end(), {apex, a1, a0});
                        const unsigned r0 = static_cast<unsigned>(rings * segs + sgi), r1 = static_cast<unsigned>(rings * segs + (sgi + 1) % segs);
                        tri.insert(tri.end(), {under, r0, r1});
                    }
                    appendSmooth(d.fungi, pos, tri, [&](Vec3 q, Vec3 n) {
                        if (n.y < -.2f) return glow * .35f;  // gills
                        const float spot = smooth01(.25f, .45f, field.noise.perlin3(q.x * 30.f, q.y * 30.f, q.z * 30.f));
                        return mix3(glow * .85f, mix3(glow, {1, 1, 1}, .7f), spot);
                    });
                };
                const int clusters = 3 + static_cast<int>(c.R * .9f);
                for (int k = 0; k < clusters; ++k) {
                    for (int attempt = 0; attempt < 12; ++attempt) {
                        const float a = cr.range(0, kTwoPi), r = c.R * cr.range(.45f, .9f);
                        const float x = c.x + dm::cos(a) * r, z = c.z + dm::sin(a) * r;
                        if (!lanesClear(c, id, x, z, .5f) || !vacant(id, x, z, .5f) || !dry(x, z, .5f)) continue;
                        const float y = field.surfaceY(x, z, field.chamberFloor(c, x, z));
                        if (field.cave({x, y + .6f, z}) > -.1f) continue;
                        const int n = 4 + static_cast<int>(cr.unit() * 8);
                        for (int j = 0; j < n; ++j) {
                            const float jx = x + cr.range(-.45f, .45f), jz = z + cr.range(-.45f, .45f);
                            const float jy = field.surfaceY(jx, jz, y);
                            mushroom({jx, jy, jz}, cr.range(.1f, .45f), cr.range(-.25f, .25f), cr.range(0, kTwoPi));
                        }
                        occupied[id].push_back({x, z, .55f});
                        DungeonLevelLight l;
                        l.position = {x, y + .45f, z};
                        l.color = glow; l.intensity = .7f; l.radius = 2.8f; l.flicker = false; l.room = id;
                        d.lights.push_back(l);
                        break;
                    }
                }
                // Giant mushrooms in halls and big grottos.
                const int giants = c.R > p.minRadius + (p.maxRadius - p.minRadius) * .4f ? 1 + static_cast<int>(cr.unit() * 2.f) : 0;
                for (int k = 0; k < giants; ++k)
                    for (int attempt = 0; attempt < 16; ++attempt) {
                        const float a = cr.range(0, kTwoPi), r = c.R * cr.range(.35f, .7f), h = cr.range(1.1f, 2.f);
                        const float x = c.x + dm::cos(a) * r, z = c.z + dm::sin(a) * r;
                        if (!lanesClear(c, id, x, z, 1.f) || !vacant(id, x, z, 1.f) || !dry(x, z, 1.f)) continue;
                        const float y = field.surfaceY(x, z, field.chamberFloor(c, x, z));
                        if (field.cave({x, y + h + .4f, z}) > -.2f || (p.cutawayHeight > 0 && h + .5f > p.cutawayHeight)) continue;
                        mushroom({x, y, z}, h, cr.range(-.15f, .15f), cr.range(0, kTwoPi));
                        occupied[id].push_back({x, z, h * .5f});
                        DungeonLevelLight l;
                        l.position = {x, y + h * .8f, z};
                        l.color = glow; l.intensity = 1.f; l.radius = 4.f; l.flicker = false; l.room = id;
                        d.lights.push_back(l);
                        break;
                    }
            }
        }
    }

    // ---- drips and fog (data for particle and fog effects)
    {
        Rng dr(p.seed * 1009u + 17u);
        auto ceilingAbove = [&](Vec3 q) {
            float y = q.y + .2f;
            for (int i = 0; i < 80 && field.cave({q.x, y, q.z}) < 0; ++i) y += .15f;
            if (p.cutawayHeight > 0) {
                float fb = 0;
                field.cave(q, &fb);
                y = std::min(y, field.capAt(q.x, q.z, fb));
            }
            return y - .05f;
        };
        for (unsigned id = 0; id < ch.size() && p.drips > 0; ++id) {
            const Chamber& c = ch[id];
            const int n = static_cast<int>(p.drips * (2.f + c.R * .6f) + .5f);
            for (int k = 0; k < n; ++k) {
                CaveDrip dp;
                dp.chamber = id;
                std::vector<const CavePuddle*> here;
                for (const auto& pd : d.puddles) if (pd.chamber == id) here.push_back(&pd);
                if (!here.empty() && dr.unit() < .55f) {
                    const CavePuddle& pd = *here[dr.index(here.size())];
                    const float a = dr.range(0, kTwoPi), r = pd.radius * dr.range(0, .6f);
                    dp.impact = pd.center + Vec3{dm::cos(a) * r, 0, dm::sin(a) * r};
                    dp.intoWater = true;
                } else {
                    const float a = dr.range(0, kTwoPi), r = c.R * dr.range(0, .8f);
                    const float x = c.x + dm::cos(a) * r, z = c.z + dm::sin(a) * r;
                    dp.impact = {x, field.surfaceY(x, z, field.chamberFloor(c, x, z)), z};
                }
                dp.source = {dp.impact.x, ceilingAbove(dp.impact), dp.impact.z};
                if (dp.source.y < dp.impact.y + .6f) continue;
                dp.interval = dr.range(.6f, 3.5f);
                d.drips.push_back(dp);
            }
        }
        if (p.fog > 0) {
            for (const auto& pd : d.puddles)
                if (pd.radius > .9f) d.fog.push_back({pd.center, pd.radius * 1.7f, .8f, .35f * p.fog});
            for (const auto& st : d.streams)
                for (std::size_t i = 0; i < st.path.size(); i += 16) d.fog.push_back({st.path[i], 2.2f, .55f, .25f * p.fog});
        }
    }

    // ---- Atmosphere: light shafts, dust / spores and caustic patches (data for effects)
    {
        auto ceilingY = [&](Vec3 q) {
            float y = q.y + .2f;
            for (int i = 0; i < 120 && field.cave({q.x, y, q.z}) < 0; ++i) y += .15f;
            return y - .05f;
        };
        for (unsigned id = 0; id < ch.size(); ++id) {
            Rng lr(p.seed * 7727u + id * 53u + 99u);
            for (const Chimney& cm : ch[id].chimneys) {
                const float fy = field.surfaceY(cm.x, cm.z, field.chamberFloor(ch[id], cm.x, cm.z));
                const Vec3 foot{cm.x, fy, cm.z};
                const float ceil = ceilingY({cm.x, fy + .5f, cm.z});
                CaveLightShaft sh;
                sh.foot = foot;
                sh.top = {cm.x, ceil + p.shellThickness, cm.z};
                sh.ceilingY = ceil;
                sh.radius = cm.r;
                sh.intensity = lr.range(.7f, 1.f);
                sh.chamber = id;
                d.shafts.push_back(sh);
                DungeonLevelLight l;
                l.position = foot + Vec3{0, 1.4f, 0};
                l.color = {.78f, .86f, 1.f};
                l.intensity = .8f * sh.intensity;
                l.radius = std::max(3.5f, ch[id].R * .8f);
                l.flicker = false;
                l.room = id;
                d.lights.push_back(l);
                if (p.dust > 0)
                    d.dust.push_back({foot, cm.r * 1.4f, std::max(1.f, ceil - fy), .5f * p.dust, false, id});
            }
            // Ambient dust in big halls, spores in fungal chambers.
            const Chamber& c = ch[id];
            if (p.dust > 0 && c.type == CaveChamberType::Hall)
                d.dust.push_back({{c.x, field.surfaceY(c.x, c.z, field.chamberFloor(c, c.x, c.z)), c.z}, c.R * .7f, 2.6f, .16f * p.dust, false, id});
        }
        if (p.dust > 0)
            for (unsigned id : d.fungalChambers) {
                const Chamber& c = ch[id];
                d.dust.push_back({{c.x, field.surfaceY(c.x, c.z, field.chamberFloor(c, c.x, c.z)), c.z}, c.R * .6f, 2.2f, .3f * p.dust, true, id});
            }
        if (p.caustics > 0) {
            Rng cr(p.seed * 4099u + 53u);
            auto patches = [&](Vec3 water, float reach, unsigned chamber) {
                const int n = std::max(1, static_cast<int>(p.caustics * 5.f + .5f));
                const float a0 = cr.range(0, kTwoPi);
                for (int k = 0; k < n; ++k) {
                    const float a = a0 + kTwoPi * static_cast<float>(k) / static_cast<float>(n) + cr.range(-.25f, .25f);
                    const Vec3 dir{dm::cos(a), 0, dm::sin(a)};
                    const Vec3 from = water + Vec3{0, .35f + cr.range(0, .5f), 0};
                    float t = .3f;
                    while (t < reach && field.cave(from + dir * t) < 0) t += .15f;
                    if (t >= reach) continue;
                    const Vec3 hit = from + dir * (t - .05f);
                    const float e = .12f;
                    const Vec3 grad{field.cave(hit + Vec3{e, 0, 0}) - field.cave(hit - Vec3{e, 0, 0}),
                                    field.cave(hit + Vec3{0, e, 0}) - field.cave(hit - Vec3{0, e, 0}),
                                    field.cave(hit + Vec3{0, 0, e}) - field.cave(hit - Vec3{0, 0, e})};
                    const Vec3 nrm = safeNormalize(grad * -1.f, dir * -1.f);
                    d.caustics.push_back({hit, nrm, cr.range(.8f, 1.5f), clampf(.45f + .55f * p.caustics * cr.range(.7f, 1.f), 0.f, 1.f), chamber});
                }
            };
            for (const auto& pd : d.puddles)
                if (pd.radius > .9f) patches(pd.center, pd.radius * 3.f + 6.f, pd.chamber);
            for (const auto& st : d.streams)
                for (std::size_t i = 0; i < st.path.size(); i += 24) {
                    unsigned chamber = st.chambers.empty() ? 0u : st.chambers.front();
                    patches(st.path[i], 6.f, chamber);
                }
        }
    }

    // ---- props: era lights and a few containers/tools on flat, dry floor
    for (unsigned id = 0; id < ch.size() && p.furnish; ++id) {
        const Chamber& c = ch[id];
        Rng pr(p.seed * 31337u + id * 7907u + 11u);
        auto place = [&](int role, float ringLo, float ringHi, float maxRange) {
            const auto kinds = kindsFor(p.era, role);
            auto pl = placementOf(p.era, kinds[pr.index(kinds.size())], static_cast<unsigned>(p.seed * 977u + id * 131u + static_cast<unsigned>(d.props.size()) * 17u + 5u));
            PropAsset asset;
            if (!generatePlacedProp(pl, asset, 1)) return false;
            const float rx = std::max(-asset.bounds.minimum.x, asset.bounds.maximum.x), rz = std::max(-asset.bounds.minimum.z, asset.bounds.maximum.z);
            const float rad = std::sqrt(rx * rx + rz * rz);
            for (int attempt = 0; attempt < 40; ++attempt) {
                const float a = pr.range(0, kTwoPi), r = c.R * pr.range(ringLo, ringHi);
                const float x = c.x + dm::cos(a) * r, z = c.z + dm::sin(a) * r, yaw = pr.range(0, kTwoPi);
                if (!lanesClear(c, id, x, z, rad) || !vacant(id, x, z, rad) || !dry(x, z, rad)) continue;
                const float g = field.chamberFloor(c, x, z);
                float ymin = 1e9f, ymax = -1e9f;
                for (int k = 0; k < 5; ++k) {
                    const Vec3 off = k == 4 ? Vec3{} : rotYaw(Vec3{k & 1 ? rx : -rx, 0, k & 2 ? rz : -rz}, yaw);
                    const float y = field.surfaceY(x + off.x, z + off.z, g);
                    ymin = std::min(ymin, y); ymax = std::max(ymax, y);
                }
                if (ymax - ymin > maxRange) continue;
                if (field.cave({x, ymax + asset.bounds.maximum.y + .1f, z}) > -.05f) continue; // headroom
                pl.position = {x, ymax - .01f, z};
                pl.yaw = yaw;
                pl.room = id;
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
                    l.color = h.color; l.intensity = h.intensity; l.radius = h.radius * 1.3f; l.flicker = h.flicker;
                    l.room = id;
                    d.lights.push_back(l);
                }
                occupied[id].push_back({x, z, rad + .1f});
                d.props.push_back(pl);
                return true;
            }
            return false;
        };
        const int lights = 1 + (c.type == CaveChamberType::Hall || c.type == CaveChamberType::Entrance ? 1 : 0);
        int lit = 0;
        for (int k = 0; k < lights; ++k) lit += place(0, .35f, .75f, .16f);
        if (!lit) for (int k = 0; k < 6 && !lit; ++k) lit = place(0, .1f, .8f, .35f);
        const int boxes = c.type == CaveChamberType::Entrance ? 3 : c.type == CaveChamberType::Grotto ? static_cast<int>(pr.unit() * 3.f) : (pr.unit() < .4f ? 1 : 0);
        for (int k = 0; k < boxes; ++k) place(1, .45f, .85f, .14f);
        if (c.type == CaveChamberType::Entrance || pr.unit() < .25f) place(2, .3f, .8f, .1f);
    }

    // ---- mines: wooden frames, rails, carts, storage niches and cave-ins
    {
        std::vector<unsigned> mineIds;
        for (unsigned t = 0; t < tu.size(); ++t) if (tu[t].mine) mineIds.push_back(t);
        Rng mr(p.seed * 8821u + 71u);
        const Vec3 ironCol{.2f, .19f, .19f}, upv{0, 1, 0};
        auto woodCol = [&]() { return mix3(Vec3{.3f, .2f, .12f}, Vec3{.46f, .33f, .2f}, mr.unit()); };
        // Box between two points: `hh` half height, `hw` half width.
        auto segBox = [&](MeshData& m, Vec3 a, Vec3 b, float hh, float hw, Vec3 col) {
            const Vec3 v = b - a;
            const float horiz = std::hypot(v.x, v.z), len = std::sqrt(horiz * horiz + v.y * v.y);
            if (len < 1e-4f) return;
            box(m, (a + b) * .5f, {len * .5f, hh, hw}, std::atan2(-v.z, v.x), 0.f, std::atan2(v.y, horiz), col);
        };
        // Eight-sided prism (cart wheel) around an axis in the xz plane.
        auto prism = [&](MeshData& m, Vec3 c, Vec3 axis, float r, float hw, Vec3 col) {
            MeshOut o{&m};
            const std::size_t firstIndex = m.indices.size();
            const Vec3 u = upv, w{-axis.z, 0, axis.x};
            const int segs = 8;
            const unsigned first = static_cast<unsigned>(m.vertexCount());
            for (int k = 0; k < segs; ++k) {
                const float a = kTwoPi * static_cast<float>(k) / segs;
                const Vec3 rad = u * dm::cos(a) + w * dm::sin(a);
                o.vertex(c + rad * r - axis * hw, rad, col);
                o.vertex(c + rad * r + axis * hw, rad, col);
            }
            for (int k = 0; k < segs; ++k) {
                const unsigned i0 = first + static_cast<unsigned>(2 * k), i1 = first + static_cast<unsigned>(2 * ((k + 1) % segs));
                o.quad(i0, i0 + 1, i1 + 1, i1);
            }
            for (int e = -1; e <= 1; e += 2) {
                const unsigned centre = o.vertex(c + axis * (static_cast<float>(e) * hw), axis * static_cast<float>(e), col * .85f);
                const unsigned ring = static_cast<unsigned>(m.vertexCount());
                for (int k = 0; k < segs; ++k) {
                    const float a = kTwoPi * static_cast<float>(k) / segs;
                    o.vertex(c + (u * dm::cos(a) + w * dm::sin(a)) * r + axis * (static_cast<float>(e) * hw), axis * static_cast<float>(e), col * .85f);
                }
                for (int k = 0; k < segs; ++k) o.tri(centre, ring + static_cast<unsigned>(k), ring + static_cast<unsigned>((k + 1) % segs));
            }
            // make every triangle face along its vertex normal
            for (std::size_t i = firstIndex; i + 2 < m.indices.size(); i += 3) {
                const Vec3 a = vpos(m, m.indices[i]), b = vpos(m, m.indices[i + 1]), cc = vpos(m, m.indices[i + 2]);
                const Vec3 n = vnrm(m, m.indices[i]);
                const Vec3 e1 = b - a, e2 = cc - a;
                const Vec3 gn{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x};
                if (gn.x * n.x + gn.y * n.y + gn.z * n.z < 0) std::swap(m.indices[i + 1], m.indices[i + 2]);
            }
        };
        auto ceilingAt = [&](float x, float z, float fy) {
            float y = fy + .6f;
            for (int i = 0; i < 60 && field.cave({x, y, z}) < 0; ++i) y += .1f;
            return y - .04f;
        };
        // Two posts and a cap beam across `across` at `q`; false when the spot is not a clean gallery profile.
        auto frame = [&](Vec3 q, Vec3 across, float half, float* floorY, float tol = .5f) {
            float fy[2], cy[2];
            Vec3 foot[2];
            for (int k = 0; k < 2; ++k) {
                const float sg = k ? 1.f : -1.f;
                foot[k] = q + across * (sg * half);
                fy[k] = field.surfaceY(foot[k].x, foot[k].z, q.y);
                cy[k] = ceilingAt(foot[k].x, foot[k].z, fy[k]);
                if (cy[k] - fy[k] < 1.5f || std::fabs(fy[k] - q.y) > tol) return false;
            }
            const float beamY = std::min(cy[0], cy[1]) - .12f;
            for (int k = 0; k < 2; ++k) {
                const float sg = k ? 1.f : -1.f;
                segBox(d.timber, {foot[k].x, fy[k] - .04f, foot[k].z}, {foot[k].x - across.x * sg * .06f, beamY - .1f, foot[k].z - across.z * sg * .06f}, .1f, .1f, woodCol());
            }
            const Vec3 a = foot[0] - across * .3f, b = foot[1] + across * .3f;
            segBox(d.timber, {a.x, beamY, a.z}, {b.x, beamY, b.z}, .11f, .13f, woodCol());
            if (floorY) *floorY = std::min(fy[0], fy[1]);
            return true;
        };
        auto frameAt = [&](const Tunnel& T, float s) {
            const Vec3 q = T.pointAt(s), q2 = T.pointAt(std::min(T.L, s + .3f)), q1 = T.pointAt(std::max(0.f, s - .3f));
            const Vec3 tan = safeNormalize(Vec3{q2.x - q1.x, 0, q2.z - q1.z}, {1, 0, 0});
            return std::pair<Vec3, Vec3>{q, tan};
        };
        auto inFlood = [&](unsigned ti, float s, float pad) {
            for (const FloodRange& fr : field.floods) if (fr.tunnel == ti && s > fr.s0 - pad && s < fr.s1 + pad) return true;
            return false;
        };
        std::vector<std::vector<float>> caveIns(tu.size());   // arc length of the cave-ins per tunnel
        for (unsigned ti : mineIds) {
            const Tunnel& T = tu[ti];
            if (p.collapse > 0 && T.s1 - T.s0 > 7.f) {
                const int n = std::min(2, static_cast<int>(p.collapse * (.4f + T.L / 12.f) + mr.unit()));
                for (int k = 0; k < n; ++k) {
                    const float s = mr.range(T.s0 + 3.f, T.s1 - 3.f);
                    bool near = false;
                    for (float o : caveIns[ti]) near = near || std::fabs(o - s) < 3.f;
                    near = near || inFlood(ti, s, 1.5f);
                    for (const NicheInfo& ni : nicheInfo) near = near || (ni.tunnel == ti && std::fabs(ni.s - s) < ni.g.hl + 2.f);
                    if (near) continue;
                    caveIns[ti].push_back(s);
                    const auto [q, tan] = frameAt(T, s);
                    const Vec3 perp{-tan.z, 0, tan.x};
                    const float side = mr.unit() < .5f ? -1.f : 1.f, radius = mr.range(.9f, 1.2f);
                    const Vec3 c = q + perp * (side * T.w * .55f);
                    const float fy = field.surfaceY(c.x, c.z, q.y);
                    d.collapses.push_back({{c.x, fy, c.z}, radius, ti});
                    const int rocks = 10 + static_cast<int>(mr.unit() * 7.f);
                    for (int j = 0; j < rocks; ++j) {
                        const float an = mr.range(0, kTwoPi), rr = radius * std::sqrt(mr.unit());
                        const float x = c.x + dm::cos(an) * rr, z = c.z + dm::sin(an) * rr;
                        const float rad = mr.range(.08f, .3f) * (1.f - .45f * rr / radius), yaw = mr.range(0, kTwoPi), tone = mr.range(.7f, 1.15f);
                        const float y = field.surfaceY(x, z, fy) + (1.f - rr / radius) * .35f;
                        if (field.cave({x, y + .3f, z}) > -.05f) continue;
                        std::vector<Vec3> pos(ico1.size());
                        for (std::size_t i = 0; i < ico1.size(); ++i)
                            pos[i] = rotYaw(Vec3{ico1[i].x * rad * 1.3f, ico1[i].y * rad * .8f, ico1[i].z * rad}, yaw) + Vec3{x, y, z};
                        appendSmooth(d.stones, pos, tri1, [&](Vec3, Vec3) { return Vec3{.3f, .28f, .25f} * tone; });
                    }
                    // Beams that fell from the wall and lean against the heap.
                    for (int j = 0; j < 2; ++j) {
                        const float along = mr.range(-.7f, .7f);
                        const Vec3 top = q + perp * (side * (T.w - .12f)) + tan * along;
                        const Vec3 foot = q + perp * (side * T.w * mr.range(.4f, .6f)) + tan * (along + mr.range(-.6f, .6f));
                        const float ty = std::min(fy + mr.range(1.3f, 1.9f), ceilingAt(top.x, top.z, fy) - .1f);
                        segBox(d.timber, {top.x, ty, top.z}, {foot.x, fy + .16f, foot.z}, .09f, .09f, woodCol() * .85f);
                    }
                }
            }
            // Support frames; none where the roof came down.
            const float spacing = p.timberSpacing;
            int fi = 0;
            for (float s = T.s0 + 1.2f + mr.range(0, spacing * .5f); s < T.s1 - 1.f; s += spacing, ++fi) {
                bool skip = false;
                for (float o : caveIns[ti]) skip = skip || std::fabs(o - s) < 1.6f;
                if (skip) continue;
                const auto [q, tan] = frameAt(T, s);
                const Vec3 perp{-tan.z, 0, tan.x};
                float fy = q.y;
                if (!frame(q, perp, T.w - .22f, &fy, inFlood(ti, s, .3f) ? 1.1f : .5f)) continue;
                d.frames.push_back({{q.x, fy, q.z}, std::atan2(-perp.z, perp.x), ti});
                if (fi % 3 == 1) {
                    DungeonLevelLight l;
                    l.position = {q.x, fy + 1.9f, q.z};
                    l.color = {1.f, .72f, .4f};
                    l.intensity = .55f; l.radius = 5.f; l.flicker = true; l.room = T.a;
                    d.lights.push_back(l);
                }
            }
            // Rails and sleepers on the floor, mine carts on the rails.
            if (p.rails && T.s1 - T.s0 > 3.f) {
                CaveRail rail;
                rail.tunnel = ti;
                std::vector<Vec3> c, tg;
                for (float s = T.s0; s <= T.s1 + 1e-3f; s += .6f) {
                    const auto [q, tan] = frameAt(T, s);
                    c.push_back({q.x, field.surfaceY(q.x, q.z, q.y), q.z});
                    tg.push_back(tan);
                }
                rail.path = c;
                for (std::size_t i = 0; i + 1 < c.size(); ++i) {
                    const Vec3 pa{-tg[i].z, 0, tg[i].x}, pb{-tg[i + 1].z, 0, tg[i + 1].x};
                    for (float sg : {-1.f, 1.f})
                        segBox(d.iron, c[i] + pa * (sg * .3f) + upv * .07f, c[i + 1] + pb * (sg * .3f) + upv * .07f, .045f, .03f, ironCol * mr.range(.85f, 1.15f));
                    if (i % 2 == 0) box(d.timber, c[i] + upv * .03f, {.06f, .035f, .46f}, std::atan2(-tg[i].z, tg[i].x), 0.f, 0.f, woodCol());
                }
                d.rails.push_back(rail);
                const int carts = T.s1 - T.s0 > 6.f ? std::min(3, static_cast<int>(p.carts * (1.f + T.L / 12.f) + mr.unit())) : 0;
                for (int k = 0; k < carts; ++k) {
                    const float s = mr.range(T.s0 + 2.5f, T.s1 - 2.5f);
                    bool blocked = false;
                    for (float o : caveIns[ti]) blocked = blocked || std::fabs(o - s) < 2.2f;
                    blocked = blocked || inFlood(ti, s, 1.f);
                    for (const NicheInfo& ni : nicheInfo) blocked = blocked || (ni.tunnel == ti && std::fabs(ni.s - s) < ni.g.hl + 1.2f);
                    for (const auto& oc : d.carts) blocked = blocked || (oc.tunnel == ti && std::hypot(oc.position.x - T.pointAt(s).x, oc.position.z - T.pointAt(s).z) < 2.f);
                    if (blocked) continue;
                    const auto [q, tan] = frameAt(T, s);
                    const Vec3 side{-tan.z, 0, tan.x};
                    const Vec3 at{q.x, field.surfaceY(q.x, q.z, q.y), q.z};
                    const float yaw = std::atan2(-tan.z, tan.x);
                    auto place = [&](float lf, float ln, float ly) { return at + tan * lf + side * ln + upv * ly; };
                    box(d.timber, place(0, 0, .3f), {.5f, .03f, .3f}, yaw, 0, 0, woodCol());
                    for (float sg : {-1.f, 1.f}) {
                        box(d.timber, place(0, sg * .31f, .5f), {.5f, .2f, .025f}, yaw, 0, 0, woodCol());
                        box(d.timber, place(sg * .5f, 0, .5f), {.025f, .2f, .3f}, yaw, 0, 0, woodCol());
                        segBox(d.iron, place(-.5f, sg * .32f, .71f), place(.5f, sg * .32f, .71f), .02f, .03f, ironCol);
                        for (float lf : {-.32f, .32f}) prism(d.iron, place(lf, sg * .31f, .14f), side, .14f, .03f, ironCol * 1.1f);
                    }
                    const int lumps = 4 + static_cast<int>(mr.unit() * 4.f);
                    for (int j = 0; j < lumps; ++j) {
                        const Vec3 lp = place(mr.range(-.38f, .38f), mr.range(-.2f, .2f), .62f + mr.range(0, .06f));
                        const float rad = mr.range(.07f, .15f), lyaw = mr.range(0, kTwoPi), tone = mr.range(.8f, 1.2f);
                        std::vector<Vec3> pos(ico1.size());
                        for (std::size_t i = 0; i < ico1.size(); ++i) pos[i] = rotYaw(Vec3{ico1[i].x * rad * 1.2f, ico1[i].y * rad * .8f, ico1[i].z * rad}, lyaw) + lp;
                        appendSmooth(d.stones, pos, tri1, [&](Vec3, Vec3) { return Vec3{.36f, .3f, .22f} * tone; });
                    }
                    d.carts.push_back({at, yaw, ti});
                }
            }
        }
        // Storage niches: a frame at the mouth, containers, tools and a light inside.
        for (const NicheInfo& ni : nicheInfo) {
            const Tunnel& T = tu[ni.tunnel];
            const Niche& g = ni.g;
            const Vec3 tanv{g.tx, 0, g.tz}, out{-g.tz * ni.side, 0, g.tx * ni.side};
            const Vec3 center{g.x, field.surfaceY(g.x, g.z, g.fy), g.z};
            const Vec3 mouth = center - out * (g.hd - .15f);
            CaveStorageNiche cn;
            cn.center = center;
            cn.mouth = {mouth.x, field.surfaceY(mouth.x, mouth.z, g.fy), mouth.z};
            cn.yaw = std::atan2(-g.tz, g.tx);
            cn.tunnel = ni.tunnel;
            d.niches.push_back(cn);
            frame(cn.mouth, tanv, g.hl - .2f, nullptr);
            for (int k = 0; k < 3 && p.furnish; ++k) {
                const int role = k == 0 ? 0 : (mr.unit() < .2f ? 2 : 1);
                const auto kinds = kindsFor(p.era, role);
                auto pl = placementOf(p.era, kinds[mr.index(kinds.size())], static_cast<unsigned>(p.seed * 977u + ni.tunnel * 131u + static_cast<unsigned>(d.props.size()) * 17u + 9u));
                PropAsset asset;
                if (!generatePlacedProp(pl, asset, 1)) continue;
                const float rx = std::max(-asset.bounds.minimum.x, asset.bounds.maximum.x), rz = std::max(-asset.bounds.minimum.z, asset.bounds.maximum.z);
                const float rad = std::sqrt(rx * rx + rz * rz);
                for (int attempt = 0; attempt < 20; ++attempt) {
                    const float u = mr.range(-g.hl + rad + .2f, g.hl - rad - .2f), v = mr.range(-g.hd + rad + .25f, g.hd - rad - .2f);
                    if (g.hl - rad - .2f < -g.hl + rad + .2f || g.hd - rad - .2f < -g.hd + rad + .25f) break;
                    const float x = center.x + tanv.x * u + out.x * v, z = center.z + tanv.z * u + out.z * v, yaw = mr.range(0, kTwoPi);
                    bool ok = true;
                    for (const auto& o : d.props) ok = ok && std::hypot(o.position.x - x, o.position.z - z) > rad + .35f;
                    if (!ok) continue;
                    const float y = field.surfaceY(x, z, g.fy);
                    if (field.cave({x, y + asset.bounds.maximum.y + .1f, z}) > -.05f) continue;   // head room
                    pl.position = {x, y - .01f, z};
                    pl.yaw = yaw;
                    pl.room = T.a;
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
                        l.color = h.color; l.intensity = h.intensity; l.radius = h.radius * 1.3f; l.flicker = h.flicker;
                        l.room = T.a;
                        d.lights.push_back(l);
                    }
                    d.props.push_back(pl);
                    break;
                }
            }
        }
    }

    // ---- water works: flooded galleries (water strip), footbridges, jetties and boardwalks
    {
        const Vec3 upv{0, 1, 0};
        for (const FloodRange& fr : field.floods) {
            const Tunnel& T = tu[fr.tunnel];
            CaveFlood cf;
            cf.tunnel = fr.tunnel; cf.s0 = fr.s0; cf.s1 = fr.s1; cf.depth = fr.depth; cf.width = 2.f * (T.w - .05f);
            MeshOut o{&d.water};
            int prev = -1;
            const int n = std::max(2, static_cast<int>((fr.s1 - fr.s0) / .5f));
            for (int i = 0; i <= n; ++i) {
                const float sA = fr.s0 + (fr.s1 - fr.s0) * static_cast<float>(i) / static_cast<float>(n);
                const Vec3 q = T.pointAt(sA), q2 = T.pointAt(std::min(T.L, sA + .3f)), q1 = T.pointAt(std::max(0.f, sA - .3f));
                const Vec3 tan = safeNormalize(Vec3{q2.x - q1.x, 0, q2.z - q1.z}, {1, 0, 0});
                const Vec3 side{-tan.z, 0, tan.x};
                const float lvl = T.rampAt(sA) - .1f;
                cf.path.push_back({q.x, lvl, q.z});
                const unsigned first = static_cast<unsigned>(d.water.vertexCount());
                for (int k = 0; k < 2; ++k) {
                    const float sg = k ? 1.f : -1.f;
                    o.vertex(Vec3{q.x, lvl, q.z} + side * (sg * (T.w - .05f)), upv, Vec3{.14f, .22f, .24f}, static_cast<float>(k), sA * .5f);
                }
                if (prev >= 0) {
                    const unsigned q0 = static_cast<unsigned>(prev);
                    o.quad(q0, q0 + 1, first + 1, first);
                }
                prev = static_cast<int>(first);
            }
            d.floods.push_back(cf);
        }
        if (p.bridges > 0) {
            Rng br(p.seed * 4421u + 61u);
            const Vec3 woodA{.3f, .2f, .12f}, woodB{.46f, .33f, .2f};
            auto wood = [&]() { return mix3(woodA, woodB, br.unit()); };
            // Plank deck along a center line (at least two points), with a stringer on each side.
            auto deck = [&](const std::vector<Vec3>& pts, float width) {
                for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
                    const Vec3 a = pts[i], b = pts[i + 1], v = b - a;
                    const float horiz = std::hypot(v.x, v.z), len = std::sqrt(horiz * horiz + v.y * v.y);
                    if (len < 1e-3f) continue;
                    const float yaw = std::atan2(-v.z, v.x), tilt = std::atan2(v.y, horiz);
                    const Vec3 dir = v / len, side{-v.z / std::max(horiz, 1e-4f), 0, v.x / std::max(horiz, 1e-4f)};
                    for (float t = .12f; t < len - .05f; t += .27f) {
                        const float jitter = br.range(-.015f, .015f);
                        box(d.timber, a + dir * t + upv * jitter, {.1f, .03f, width * .5f + br.range(0.f, .03f)}, yaw, 0.f, tilt, wood());
                    }
                    for (float sg : {-1.f, 1.f})
                        box(d.timber, (a + b) * .5f + side * (sg * (width * .5f - .06f)) - upv * .08f, {len * .5f, .045f, .045f}, yaw, 0.f, tilt, wood() * .85f);
                }
            };
            auto post = [&](Vec3 top, float bottomY, float half) {
                const float h = std::max(.05f, (top.y - bottomY) * .5f);
                box(d.timber, {top.x, bottomY + h, top.z}, {half, h, half}, br.range(0, kTwoPi), 0.f, 0.f, wood() * .8f);
            };
            auto propNear = [&](Vec3 c, float r) {
                for (const auto& o : d.props) if (std::hypot(o.position.x - c.x, o.position.z - c.z) < r) return true;
                return false;
            };
            // Footbridges over streams, inside chambers.
            for (std::size_t si = 0; si < builds.size(); ++si) {
                const StreamBuild& sb = builds[si];
                const std::vector<Vec3>& P = sb.river.pts;
                for (unsigned id : sb.stream.chambers) {
                    const Chamber& c = ch[id];
                    if (br.unit() >= p.bridges * .8f) continue;
                    std::vector<std::size_t> cand;
                    for (std::size_t i = 2; i + 2 < P.size(); ++i) {
                        if (std::hypot(P[i].x - c.x, P[i].z - c.z) > c.R * .6f) continue;
                        if (std::hypot(P[i].x - P.front().x, P[i].z - P.front().z) < sb.springPoolR * 1.6f) continue;
                        if (std::hypot(P[i].x - P.back().x, P[i].z - P.back().z) < sb.endPoolR * 1.3f) continue;
                        cand.push_back(i);
                    }
                    for (int attempt = 0; attempt < 6 && !cand.empty(); ++attempt) {
                        const std::size_t i = cand[br.index(cand.size())];
                        const Vec3 tan = safeNormalize(Vec3{P[i + 1].x - P[i - 1].x, 0, P[i + 1].z - P[i - 1].z}, {1, 0, 0});
                        const Vec3 side{-tan.z, 0, tan.x};
                        const float half = sb.river.w * .92f + .65f;
                        const Vec3 pa = Vec3{P[i].x, 0, P[i].z} + side * half, pb = Vec3{P[i].x, 0, P[i].z} - side * half;
                        const float ya = field.surfaceY(pa.x, pa.z, P[i].y + .6f), yb = field.surfaceY(pb.x, pb.z, P[i].y + .6f);
                        if (std::fabs(ya - yb) > .45f || std::fabs(ya - (sb.river.level[i] + .2f)) > .9f) continue;
                        if (field.cave({pa.x, ya + 1.4f, pa.z}) > -.1f || field.cave({pb.x, yb + 1.4f, pb.z}) > -.1f) continue;
                        if (propNear({P[i].x, 0, P[i].z}, 1.5f)) continue;
                        const float y = std::max(ya, yb) + .09f;
                        const Vec3 a{pa.x, y, pa.z}, b{pb.x, y, pb.z};
                        deck({a, b}, .95f);
                        for (const Vec3 e : {a, b}) {
                            for (float sg : {-1.f, 1.f}) {
                                const Vec3 lat = tan * (sg * .45f);
                                post({e.x + lat.x, y + .8f, e.z + lat.z}, y - .35f, .04f);
                            }
                        }
                        for (float sg : {-1.f, 1.f}) {
                            const Vec3 lat = tan * (sg * .45f);
                            const Vec3 ra{a.x + lat.x, y + .8f, a.z + lat.z}, rb{b.x + lat.x, y + .8f, b.z + lat.z};
                            const Vec3 v = rb - ra;
                            box(d.timber, (ra + rb) * .5f, {std::hypot(v.x, v.z) * .5f, .03f, .035f}, std::atan2(-v.z, v.x), 0.f, 0.f, wood());
                        }
                        d.bridges.push_back({CaveBridgeKind::Footbridge, a, b, .95f, id});
                        break;
                    }
                }
            }
            // Jetties into lakes.
            for (const auto& pd : d.puddles) {
                if (!pd.lake || br.unit() >= p.bridges) continue;
                const Chamber& c = ch[pd.chamber];
                for (int attempt = 0; attempt < 10; ++attempt) {
                    const float ang = br.range(0, kTwoPi);
                    const Vec3 dir{dm::cos(ang), 0, dm::sin(ang)};
                    // Shore: first point walking outward where the floor comes up to the water level.
                    float shore = -1;
                    for (float r = pd.radius * .3f; r < pd.radius * 1.5f; r += .1f) {
                        const float x = pd.center.x + dir.x * r, z = pd.center.z + dir.z * r;
                        if (field.surfaceY(x, z, pd.center.y) > pd.center.y - .02f) { shore = r; break; }
                    }
                    if (shore < 1.2f) continue;
                    const float lenOut = std::min(2.8f, shore - .5f);
                    const Vec3 landP = Vec3{pd.center.x, 0, pd.center.z} + dir * (shore + .5f);
                    const Vec3 tipP = Vec3{pd.center.x, 0, pd.center.z} + dir * (shore - lenOut);
                    const float y0 = field.surfaceY(landP.x, landP.z, pd.center.y);
                    if (field.cave({landP.x, y0 + 1.5f, landP.z}) > -.1f || propNear(landP, 1.4f)) continue;
                    if (std::hypot(landP.x - c.x, landP.z - c.z) > c.R * .95f) continue;
                    const float y = pd.center.y + .3f;
                    const Vec3 a{landP.x, y, landP.z}, b{tipP.x, y, tipP.z};
                    deck({a, b}, .9f);
                    const Vec3 side{-dir.z, 0, dir.x};
                    for (int k = 0; k < 3; ++k)
                        for (float sg : {-1.f, 1.f}) {
                            const Vec3 q = a + (b - a) * (static_cast<float>(k) / 2.f) + side * (sg * .4f);
                            post({q.x, y, q.z}, field.surfaceY(q.x, q.z, pd.center.y) - .05f, .05f);
                        }
                    d.bridges.push_back({CaveBridgeKind::Jetty, a, b, .9f, pd.chamber});
                    break;
                }
            }
            // Boardwalks over flooded galleries.
            for (const CaveFlood& cf : d.floods) {
                if (br.unit() >= p.bridges) continue;
                const Tunnel& T = tu[cf.tunnel];
                std::vector<Vec3> line;
                for (float sA = cf.s0 + .3f; sA <= cf.s1 - .3f + 1e-3f; sA += .5f) {
                    const Vec3 q = T.pointAt(sA);
                    line.push_back({q.x, T.rampAt(sA) - .02f, q.z});
                }
                if (line.size() < 3) continue;
                deck(line, .95f);
                for (std::size_t i = 0; i < line.size(); i += 3)
                    for (float sg : {-1.f, 1.f}) {
                        const std::size_t j = std::min(i + 1, line.size() - 1);
                        const Vec3 tan = safeNormalize(Vec3{line[j].x - line[i == 0 ? 0 : i - 1].x, 0, line[j].z - line[i == 0 ? 0 : i - 1].z}, {1, 0, 0});
                        const Vec3 q = line[i] + Vec3{-tan.z, 0, tan.x} * (sg * .38f);
                        post({q.x, q.y - .09f, q.z}, field.surfaceY(q.x, q.z, q.y - .3f) - .04f, .05f);
                    }
                d.bridges.push_back({CaveBridgeKind::Boardwalk, line.front(), line.back(), .95f, cf.tunnel});
            }
        }
    }

    // ---- chambers, tunnels, sockets
    for (unsigned id = 0; id < ch.size(); ++id) {
        const Chamber& c = ch[id];
        CaveChamber out;
        out.id = id; out.type = c.type; out.radius = c.R; out.floorHeight = c.base; out.depth = c.depth; out.tunnels = c.tunnels;
        out.center = {c.x, field.surfaceY(c.x, c.z, field.chamberFloor(c, c.x, c.z)), c.z};
        d.chambers.push_back(out);
    }
    d.entrance = 0; d.exit = exitId;
    for (unsigned t = 0; t < tu.size(); ++t) {
        const Tunnel& T = tu[t];
        CaveTunnel out;
        out.id = t; out.chamberA = T.a; out.chamberB = T.b; out.width = 2.f * T.w;
        out.grade = std::fabs(T.hB - T.hA) * 1.5f / std::max(.5f, T.s1 - T.s0);
        out.mine = T.mine;
        for (int k = 0; k <= 12; ++k) {
            const Vec3 q = T.pointAt(T.L * static_cast<float>(k) / 12.f);
            out.path.push_back({q.x, field.surfaceY(q.x, q.z, q.y), q.z});
        }
        d.sockets.push_back({"tunnel/" + std::to_string(t), out.path[6], fuhgl::math::normalize(out.path[7] - out.path[5])});
        d.tunnels.push_back(std::move(out));
    }
    for (const auto& c : d.chambers) {
        const std::string key = "chamber/" + std::to_string(c.id);
        d.sockets.push_back({key + "/center", c.center, {0, 0, 1}});
        int n = 0;
        const Chamber& cc = ch[c.id];
        for (int k = 0; k < 24 && n < 3; ++k) {
            const float a = kTwoPi * static_cast<float>(k) * .382f, r = cc.R * (.25f + .45f * static_cast<float>(k % 4) / 3.f);
            const float x = cc.x + dm::cos(a) * r, z = cc.z + dm::sin(a) * r;
            if (!vacant(c.id, x, z, .45f) || !dry(x, z, .45f)) continue;
            const float y = field.surfaceY(x, z, field.chamberFloor(cc, x, z));
            if (field.cave({x, y + 1.8f, z}) > -.2f) continue;
            d.sockets.push_back({key + "/spawn_" + std::to_string(n++), {x, y, z}, fuhgl::math::normalize(Vec3{cc.x - x, 0, cc.z - z + 1e-4f})});
        }
    }
    d.sockets.push_back({"entrance", d.chambers[d.entrance].center, {0, 0, 1}});
    d.sockets.push_back({"exit", d.chambers[d.exit].center, {0, 0, 1}});
    for (std::size_t i = 0; i < d.streams.size(); ++i) {
        const auto& st = d.streams[i];
        const Vec3 sdir = builds[i].springDir;
        const std::string suffix = i ? "_" + std::to_string(i) : "";
        d.sockets.push_back({"spring" + suffix, st.springFoot, fuhgl::math::normalize(Vec3{-sdir.x, 0, -sdir.z + 1e-5f})});
        d.sockets.push_back({"river_mouth" + suffix, st.mouth, {0, 0, 1}});
    }
    d.materials = {{"rock", 0.f, .92f, {}},       {"wet_floor", 0.f, .38f, {}},          {"slick_stone", 0.f, .16f, {}},
                   {"formation", 0.f, .45f, {}},  {"water", .05f, .04f, {}},             {"flow", .05f, .06f, {}},
                   {"crystal", 0.f, .08f, {.14f, .14f, .16f}}, {"fungus", 0.f, .55f, {.12f, .14f, .13f}},
                   {"timber", 0.f, .85f, {}},     {"iron", .7f, .45f, {}}};

    // ---- bounds, hashes
    bool first = true;
    for (const MeshData* m : {&d.rock, &d.floor, &d.stones, &d.formations, &d.water, &d.flow, &d.crystals, &d.fungi, &d.timber, &d.iron})
        for (std::size_t i = 0; i < m->vertices.size(); i += MeshData::kFloatsPerVertex) {
            const Vec3 v{m->vertices[i], m->vertices[i + 1], m->vertices[i + 2]};
            if (first) { d.bounds = {v, v}; first = false; }
            d.bounds.minimum = {std::min(d.bounds.minimum.x, v.x), std::min(d.bounds.minimum.y, v.y), std::min(d.bounds.minimum.z, v.z)};
            d.bounds.maximum = {std::max(d.bounds.maximum.x, v.x), std::max(d.bounds.maximum.y, v.y), std::max(d.bounds.maximum.z, v.z)};
        }
    std::uint64_t h = 14695981039346656037ull;
    for (std::uint32_t w : {kCaveLevelGeneratorVersion, static_cast<unsigned>(ch.size()), static_cast<unsigned>(tu.size()), d.entrance, d.exit})
        h = fnvU(h, w);
    for (const auto& c : ch) { h = fnvF(h, c.x); h = fnvF(h, c.z); h = fnvF(h, c.base); h = fnvF(h, c.R); h = fnvU(h, static_cast<unsigned>(c.type)); }
    for (const auto& t : tu) { h = fnvU(h, t.a); h = fnvU(h, t.b); }
    d.topologyHash = h;
    for (const MeshData* m : {&d.rock, &d.floor, &d.stones, &d.formations, &d.water, &d.flow, &d.crystals, &d.fungi, &d.timber, &d.iron}) h = fnvMesh(h, *m);
    for (const auto& t : d.tunnels) h = fnvU(h, t.mine ? 1u : 0u);
    for (const auto& r : d.rails) for (const auto& q : r.path) for (float f : {q.x, q.y, q.z}) h = fnvF(h, f);
    for (const auto& fr : d.frames) for (float f : {fr.position.x, fr.position.y, fr.position.z, fr.yaw}) h = fnvF(h, f);
    for (const auto& ct : d.carts) for (float f : {ct.position.x, ct.position.y, ct.position.z, ct.yaw}) h = fnvF(h, f);
    for (const auto& nc : d.niches) for (float f : {nc.center.x, nc.center.y, nc.center.z, nc.mouth.x, nc.mouth.z}) h = fnvF(h, f);
    for (const auto& co : d.collapses) for (float f : {co.center.x, co.center.y, co.center.z, co.radius}) h = fnvF(h, f);
    for (const auto& fl2 : d.floods) for (float f : {fl2.s0, fl2.s1, fl2.depth}) h = fnvF(h, f);
    for (const auto& b2 : d.bridges) for (float f : {b2.start.x, b2.start.y, b2.start.z, b2.end.x, b2.end.z}) h = fnvF(h, f);
    for (const auto& pd2 : d.puddles) h = fnvU(h, pd2.lake ? 1u : 0u);
    for (const auto& dp : d.drips) for (float f : {dp.source.x, dp.source.y, dp.source.z, dp.interval}) h = fnvF(h, f);
    for (const auto& fg : d.fog) for (float f : {fg.center.x, fg.center.y, fg.center.z, fg.radius, fg.density}) h = fnvF(h, f);
    for (const auto& sh : d.shafts) for (float f : {sh.top.x, sh.top.y, sh.top.z, sh.foot.y, sh.ceilingY, sh.radius, sh.intensity}) h = fnvF(h, f);
    for (const auto& du : d.dust) for (float f : {du.center.x, du.center.y, du.center.z, du.radius, du.height, du.density}) h = fnvF(h, f);
    for (const auto& ca : d.caustics) for (float f : {ca.position.x, ca.position.y, ca.position.z, ca.normal.x, ca.normal.y, ca.normal.z, ca.radius, ca.intensity}) h = fnvF(h, f);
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
