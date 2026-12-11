// PA-3b: overgrowth (see overgrowth.hpp).
//
// A walker moves in small steps over the host surface: it picks a direction in
// the tangent plane (previous direction + climb bias + smooth wander), checks
// for a face ahead (inside corners: climb onto it), snaps the candidate to the
// closest host triangle, and wraps around convex edges when it would leave the
// surface. Ivy climbs (and descends again behind a wall top), roots descend and
// creep over floors, vines hang straight down from edges.
#include "fuhglgraphics/procedural/overgrowth.hpp"
#include "grown_detail.hpp"
#include <fuhglgraphics/math/noise.hpp>

namespace fuhglgraphics::procedural {
namespace {
using namespace grown;
using fuhgl::math::cross;
using fuhgl::math::dot;
using fuhgl::math::length;

bool validParams(const OvergrowthParams& p) {
    auto finite3 = [](const std::vector<Vec3>& v) {
        for (const Vec3& q : v) if (!std::isfinite(q.x) || !std::isfinite(q.y) || !std::isfinite(q.z)) return false;
        return v.size() <= 4000;
    };
    return p.ivyStrands >= 0 && p.ivyStrands <= 400 && inRange(p.ivyLength, .3f, 30) && inRange(p.ivyBranching, 0, 1) &&
           inRange(p.leafDensity, 0, 1) && inRange(p.leafSize, .03f, .4f) && p.rootStrands >= 0 && p.rootStrands <= 200 &&
           inRange(p.rootLength, .3f, 30) && inRange(p.rootThickness, .01f, .4f) && p.hangingVines >= 0 &&
           p.hangingVines <= 400 && inRange(p.vineLength, .2f, 10) && inRange(p.season, 0, 1) &&
           inRange(p.stepLength, .02f, .3f) && finite3(p.ivySeeds) && finite3(p.rootSeeds) && finite3(p.vineSeeds);
}

Vec3 tangentOf(Vec3 v, Vec3 n) { return v - n * dot(v, n); }

class Grower {
public:
    Grower(const TriangleGrid& g, const OvergrowthParams& p, OvergrowthMesh& out)
        : grid(g), p(p), out(out), rng(p.seed * 7919u + 13u), noise(p.seed * 2654435761u + 101u) {}

    const TriangleGrid& grid;
    const OvergrowthParams& p;
    OvergrowthMesh& out;
    Rng rng;
    math::Noise noise;
    std::vector<float> area;  // cumulative triangle area (seeding)

    bool inRegion(Vec3 q) const {
        if (p.regionMin.x > p.regionMax.x) return true;
        return q.x >= p.regionMin.x && q.y >= p.regionMin.y && q.z >= p.regionMin.z && q.x <= p.regionMax.x &&
               q.y <= p.regionMax.y && q.z <= p.regionMax.z;
    }
    Vec3 wander(Vec3 q, float salt) const {
        const float f = 1.7f;
        return {noise.perlin3(q.x * f + salt, q.y * f, q.z * f), noise.perlin3(q.x * f, q.y * f + salt + 31.f, q.z * f),
                noise.perlin3(q.x * f - 17.f, q.y * f, q.z * f + salt)};
    }
    bool randomSurface(Vec3& pos, Vec3& n) {
        if (area.empty()) {
            area.resize(grid.triangleCount());
            float acc = 0;
            for (std::size_t i = 0; i < area.size(); ++i) {
                Vec3 a, b, c, nn;
                grid.triangle(i, a, b, c, nn);
                acc += length(cross(b - a, c - a)) * .5f;
                area[i] = acc;
            }
        }
        if (area.empty() || area.back() <= 0) return false;
        const float r = rng.unit() * area.back();
        const std::size_t i = static_cast<std::size_t>(std::lower_bound(area.begin(), area.end(), r) - area.begin());
        Vec3 a, b, c;
        grid.triangle(std::min(i, area.size() - 1), a, b, c, n);
        float u = rng.unit(), v = rng.unit();
        if (u + v > 1) { u = 1 - u; v = 1 - v; }
        pos = a + (b - a) * u + (c - a) * v;
        return true;
    }
    /// Top edge: up-facing point with a drop next to it. Returns the outward direction.
    bool edgeAt(Vec3 pos, Vec3 n, Vec3& outward) {
        if (n.y < .8f) return false;
        const float a0 = rng.range(0, kTwoPi);
        for (int k = 0; k < 8; ++k) {
            const float a = a0 + kTwoPi * static_cast<float>(k) / 8.f;
            const Vec3 d{dm::cos(a), 0, dm::sin(a)};
            Vec3 q, qn;
            const Vec3 probe = pos + d * .3f + Vec3{0, .04f, 0};
            if (!grid.closest(probe, .22f, q, qn) || q.y < pos.y - .15f) { outward = d; return true; }
        }
        return false;
    }

    // ------------------------------------------------------------- walking
    struct State { Vec3 pos, n, dir; float climb; };
    /// One growth step; false when the strand cannot continue.
    bool step(State& s, float climbWeight, float wanderWeight, float salt, float off) {
        const float h = p.stepLength;
        const Vec3 up{0, 1, 0};
        Vec3 bias = tangentOf(up * s.climb, s.n);
        if (length(bias) < .15f) bias = Vec3{};  // flat face: no climb direction
        Vec3 desired = tangentOf(s.dir * .6f + safeNormalize(bias, Vec3{}) * climbWeight + wander(s.pos, salt) * wanderWeight, s.n);
        desired = safeNormalize(desired, safeNormalize(tangentOf(s.dir, s.n), {1, 0, 0}));
        // Inside corner ahead: climb onto that face.
        float t;
        Vec3 hn;
        if (grid.raycast(s.pos, desired, h * 1.6f, t, hn) && dot(hn, desired) < -.3f) {
            s.pos = s.pos + desired * std::max(0.f, t - off) + hn * off;
            s.n = hn;
            s.dir = safeNormalize(tangentOf(desired + up * s.climb, hn), desired);
            return true;
        }
        const Vec3 cand = s.pos + desired * h;
        Vec3 q, qn;
        if (grid.closest(cand, h * 2.5f, q, qn) && length((q + qn * off) - s.pos) > h * .45f && dot(qn, s.n) > .3f) {
            s.pos = q + qn * off;
            s.n = qn;
            s.dir = desired;
            return true;
        }
        // Convex edge: wrap around it (step forward and down into the old surface).
        const Vec3 wrap = cand - s.n * (h * 1.4f + off);
        if (grid.closest(wrap, h * 2.2f, q, qn) && length((q + qn * off) - s.pos) > h * .35f) {
            const Vec3 oldN = s.n;
            s.pos = q + qn * off;
            s.n = qn;
            s.dir = safeNormalize(tangentOf(desired - oldN, qn), desired);
            // Over a wall top and down the far side: ivy now descends.
            if (oldN.y > .7f && qn.y < .5f) s.climb = -std::fabs(s.climb);
            return true;
        }
        return false;
    }

    // ------------------------------------------------------------- geometry
    Vec3 leafColor(float young) {
        const Vec3 summer = mix3(Vec3{.09f, .2f, .06f}, Vec3{.2f, .36f, .1f}, young * .7f + rng.unit() * .3f);
        const Vec3 autumn = mix3(Vec3{.55f, .12f, .05f}, Vec3{.7f, .38f, .08f}, rng.unit());
        return mix3(summer, autumn, clampf(p.season * (.6f + .6f * rng.unit()), 0, 1));
    }
    void leaf(Vec3 at, Vec3 surfaceN, Vec3 along, float size, Vec3 color) {
        // Lobed ivy leaf, tip pointing roughly down/sideways, tilted off the wall.
        const Vec3 nrm = safeNormalize(surfaceN * .8f + Vec3{0, .35f, 0} + rng.onSphere() * .25f);
        Vec3 fwd = tangentOf(safeNormalize(along * .4f + Vec3{0, -.6f, 0} + rng.onSphere() * .5f), nrm);
        fwd = safeNormalize(fwd, safeNormalize(cross(nrm, {1, 0, 0})));
        const Vec3 side = cross(fwd, nrm);
        static const float outline[][2] = {{0, 0},      {.36f, .04f}, {.52f, .3f}, {.3f, .42f}, {.28f, .72f}, {0, 1.f},
                                           {-.28f, .72f}, {-.3f, .42f}, {-.52f, .3f}, {-.36f, .04f}};
        constexpr int kN = 10;
        for (int face = 0; face < 2; ++face) {
            const float sgn = face == 0 ? 1.f : -1.f;
            const Vec3 nn = nrm * sgn;
            const Vec3 base = at - nrm * (face == 0 ? 0.f : .002f);
            MeshOut o{&out.leaves};
            const unsigned c = o.vertex(base + fwd * (size * .45f) + nrm * (size * .05f), nn, color * 1.18f, .5f, .45f);
            unsigned first = 0;
            for (int k = 0; k < kN; ++k) {
                const Vec3 q = base + side * (outline[k][0] * size) + fwd * (outline[k][1] * size);
                const unsigned id = o.vertex(q, nn, color * (.85f + .1f * outline[k][1]), .5f + outline[k][0], outline[k][1]);
                if (k == 0) first = id;
            }
            for (int k = 0; k < kN; ++k) {
                const unsigned a = first + static_cast<unsigned>(k), b = first + static_cast<unsigned>((k + 1) % kN);
                if (face == 0) o.tri(c, a, b); else o.tri(c, b, a);
            }
        }
        ++out.leafCount;
    }
    void tube(MeshData& m, const std::vector<Vec3>& path, float r0, float r1, Vec3 c0, Vec3 c1, int sides) {
        if (path.size() < 2) return;
        std::vector<float> r(path.size());
        std::vector<Vec3> c(path.size());
        for (std::size_t i = 0; i < path.size(); ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(path.size() - 1);
            r[i] = r0 + (r1 - r0) * t;
            const float n = noise.perlin3(path[i].x * 4.f, path[i].y * 4.f, path[i].z * 4.f);
            c[i] = mix3(c0, c1, t) * (.85f + .3f * n);
        }
        appendTube(m, path, r, c, sides, false, true);
    }

    // ------------------------------------------------------------- strands
    void ivy(Vec3 start, Vec3 n, Vec3 dir, float maxLen, int depth, int parent, float r0) {
        State s{start + n * .012f, n, dir, 1.f};
        std::vector<Vec3> path{s.pos};
        std::vector<State> branches;
        const int maxSteps = static_cast<int>(maxLen / p.stepLength);
        const float salt = rng.range(0, 100);
        for (int i = 0; i < maxSteps; ++i) {
            if (!step(s, .65f, .45f, salt, .012f)) {
                if (depth == 0 && s.n.y > -.2f && rng.unit() < .5f) vine(s.pos, s.n, p.vineLength * rng.range(.3f, .7f), static_cast<int>(out.strands.size()));
                break;
            }
            path.push_back(s.pos);
            if (depth < 3 && rng.unit() < p.ivyBranching * p.stepLength * 3.f) {
                State b = s;
                const float a = (rng.unit() < .5f ? -1.f : 1.f) * rng.range(.6f, 1.2f);
                const Vec3 side = cross(s.n, s.dir);
                b.dir = safeNormalize(s.dir * dm::cos(a) + side * dm::sin(a));
                branches.push_back(b);
            }
        }
        if (path.size() < 3) return;
        const int id = static_cast<int>(out.strands.size());
        out.strands.push_back({OvergrowthStrand::Kind::Ivy, path, parent});
        const Vec3 woody{.24f, .19f, .13f}, green{.2f, .3f, .12f};
        tube(out.stems, path, r0, r0 * .3f, woody, green, 4);
        // Leaves: along the stem, denser and smaller toward the tip.
        for (std::size_t i = 1; i < path.size(); ++i) {
            if (rng.unit() > p.leafDensity * .9f) continue;
            const float t = static_cast<float>(i) / static_cast<float>(path.size());
            Vec3 q, qn;
            if (!grid.closest(path[i], .1f, q, qn)) qn = n;
            const Vec3 along = safeNormalize(path[i] - path[i - 1]);
            const Vec3 side = cross(qn, along) * (rng.unit() < .5f ? -1.f : 1.f);
            const float size = p.leafSize * rng.range(.7f, 1.25f) * (1.f - .45f * t);
            leaf(path[i] + side * (size * .25f) + qn * .015f, qn, along, size, leafColor(t));
        }
        const float remaining = maxLen * .55f;
        for (const State& b : branches)
            if (remaining > p.stepLength * 4) ivy(b.pos, b.n, b.dir, remaining * rng.range(.5f, 1.f), depth + 1, id, r0 * .65f);
    }

    void root(Vec3 start, Vec3 n, Vec3 dir, float maxLen, int depth, int parent, float r0) {
        State s{start, n, dir, -1.f};
        std::vector<Vec3> path{s.pos + s.n * (r0 * .35f)};
        std::vector<State> branches;
        const int maxSteps = static_cast<int>(maxLen / p.stepLength);
        const float salt = rng.range(0, 100);
        for (int i = 0; i < maxSteps; ++i) {
            const float off = r0 * .35f;
            if (!step(s, s.n.y > .7f ? 0.f : .8f, .35f, salt, off)) break;
            path.push_back(s.pos);
            if (depth < 2 && rng.unit() < .5f * p.stepLength) {
                State b = s;
                const float a = (rng.unit() < .5f ? -1.f : 1.f) * rng.range(.5f, 1.f);
                const Vec3 side = cross(s.n, s.dir);
                b.dir = safeNormalize(s.dir * dm::cos(a) + side * dm::sin(a));
                branches.push_back(b);
            }
        }
        if (path.size() < 3) return;
        const int id = static_cast<int>(out.strands.size());
        out.strands.push_back({OvergrowthStrand::Kind::Root, path, parent});
        tube(out.roots, path, r0, std::max(.006f, r0 * .2f), Vec3{.3f, .24f, .17f}, Vec3{.24f, .2f, .15f}, 7);
        for (const State& b : branches) root(b.pos, b.n, b.dir, maxLen * .45f, depth + 1, id, r0 * .55f);
    }

    void vine(Vec3 start, Vec3 n, float len, int parent) {
        // Hang from just off the surface, swaying slightly.
        Vec3 pos = start + Vec3{n.x, 0, n.z} * .03f;
        std::vector<Vec3> path{pos};
        const int steps = static_cast<int>(len / p.stepLength);
        const float salt = rng.range(0, 100);
        for (int i = 0; i < steps; ++i) {
            const Vec3 w = wander(pos, salt);
            const Vec3 d = safeNormalize(Vec3{w.x * .25f, -1.f, w.z * .25f});
            float t;
            Vec3 hn;
            if (grid.raycast(pos, d, p.stepLength * 1.5f, t, hn)) break;
            pos = pos + d * p.stepLength;
            path.push_back(pos);
        }
        if (path.size() < 4) return;
        out.strands.push_back({OvergrowthStrand::Kind::Vine, path, parent});
        tube(out.stems, path, .007f, .003f, Vec3{.22f, .2f, .12f}, Vec3{.2f, .3f, .12f}, 4);
        for (std::size_t i = 2; i < path.size(); i += 2) {
            if (rng.unit() > p.leafDensity * .7f) continue;
            const Vec3 facing = safeNormalize(Vec3{n.x, .2f, n.z} + rng.onSphere() * .6f);
            const float t = static_cast<float>(i) / static_cast<float>(path.size());
            leaf(path[i], facing, Vec3{0, -1, 0}, p.leafSize * rng.range(.55f, .9f), leafColor(t));
        }
    }

    // ------------------------------------------------------------- seeding
    void run() {
        const float h = p.stepLength;
        // Ivy: explicit seeds or the foot of steep faces.
        std::vector<std::pair<Vec3, Vec3>> ivySeeds;
        for (const Vec3& q : p.ivySeeds) {
            Vec3 s, n;
            if (grid.closest(q, 2.f, s, n)) ivySeeds.push_back({s, n});
        }
        for (int tries = 0; p.ivySeeds.empty() && static_cast<int>(ivySeeds.size()) < p.ivyStrands && tries < p.ivyStrands * 80; ++tries) {
            Vec3 s, n;
            if (!randomSurface(s, n) || std::fabs(n.y) > .4f || !inRegion(s)) continue;
            float t;
            Vec3 hn;
            if (!grid.raycast(s + n * .08f, {0, -1, 0}, .7f, t, hn) || hn.y < .6f) continue;
            ivySeeds.push_back({s - Vec3{0, t * .8f, 0}, n});
        }
        for (const auto& sd : ivySeeds) {
            Vec3 s, n;
            if (!grid.closest(sd.first + sd.second * .05f, .5f, s, n)) continue;
            const Vec3 dir = safeNormalize(tangentOf({0, 1, 0}, n), safeNormalize(tangentOf(rng.onSphere(), n)));
            ivy(s, n, dir, p.ivyLength * rng.range(.6f, 1.f), 0, -1, .014f);
        }
        // Roots and vines: explicit seeds or top edges.
        auto edgeSeeds = [&](const std::vector<Vec3>& given, int count, std::vector<std::pair<Vec3, Vec3>>& outSeeds) {
            for (const Vec3& q : given) {
                Vec3 s, n, o;
                if (grid.closest(q, 2.f, s, n)) outSeeds.push_back({s, edgeAt(s, n, o) ? o : safeNormalize(tangentOf(rng.onSphere(), n))});
            }
            for (int tries = 0; given.empty() && static_cast<int>(outSeeds.size()) < count && tries < count * 200; ++tries) {
                Vec3 s, n, o;
                if (!randomSurface(s, n) || !inRegion(s) || !edgeAt(s, n, o)) continue;
                outSeeds.push_back({s, o});
            }
        };
        std::vector<std::pair<Vec3, Vec3>> rootSeeds, vineSeeds;
        edgeSeeds(p.rootSeeds, p.rootStrands, rootSeeds);
        for (const auto& sd : rootSeeds) {
            Vec3 s, n;
            if (!grid.closest(sd.first, .5f, s, n)) continue;
            root(s, n, sd.second, p.rootLength * rng.range(.6f, 1.f), 0, -1, p.rootThickness * rng.range(.7f, 1.f));
        }
        edgeSeeds(p.vineSeeds, p.hangingVines, vineSeeds);
        for (const auto& sd : vineSeeds) {
            // Step over the edge, then hang.
            Vec3 start = sd.first + sd.second * .32f + Vec3{0, -.05f, 0};
            Vec3 q, qn;
            if (grid.closest(start, .3f, q, qn)) start = q + qn * .03f;
            vine(start, sd.second, p.vineLength * rng.range(.5f, 1.f), -1);
        }
        (void)h;
    }
};
}  // namespace

bool growOvergrowth(const std::vector<const MeshData*>& hosts, const OvergrowthParams& params, OvergrowthMesh& out,
                    std::string* error) {
    out = OvergrowthMesh{};
    if (!validParams(params)) return fail(error, "Invalid overgrowth parameters");
    TriangleGrid grid;
    grid.build(hosts, std::max(.35f, params.stepLength * 6.f));
    if (grid.empty()) return fail(error, "Overgrowth hosts have no triangles");
    Grower g(grid, params, out);
    g.run();
    std::uint64_t h = fnvU(kFnvBasis, kOvergrowthGeneratorVersion);
    h = fnvMesh(h, out.stems);
    h = fnvMesh(h, out.leaves);
    h = fnvMesh(h, out.roots);
    out.contentHash = h;
    return true;
}
}  // namespace fuhglgraphics::procedural
