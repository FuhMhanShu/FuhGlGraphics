// G38 organic road/path network: A* least-cost routing with physics costs (quadratic
// slope, critical-slope penalty -> automatic switchbacks, water/fords/bridges, swamp/
// forest/rock, existing-road merge discount), hierarchy (highway/country/trail), Catmull-Rom
// smoothing with minimum curve radius, cross-section extrusion (crowned highway, wheel-rut
// country road, trodden trail), terrain bench carving (Hanganschnitt/Damm), noise-frayed
// road mask + rut mask for the shaders/scatter, and spline props (milestones, lanterns,
// signs, guard walls). Pure CPU, deterministic per seed — see docs/world/roads.md.

#include <fuhglgraphics/procedural/bridgegen.hpp>
#include <fuhglgraphics/procedural/roadgen.hpp>

#include <fuhgl/render.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>
#include <utility>
#include <vector>

#include <fuhglgraphics/math/deterministic.hpp>

namespace dmath = fuhglgraphics::math::dmath; // P3: libm-free transcendentals

namespace fuhglgraphics::procedural {

namespace {

/// @brief Deterministic splitmix32 RNG (same stream scheme as worldgen).
struct Rng {
    std::uint32_t state;
    explicit Rng(std::uint32_t seed) : state(seed) {}
    std::uint32_t next() {
        state += 0x9E3779B9u;
        std::uint32_t z = state;
        z = (z ^ (z >> 16)) * 0x21F0AAADu;
        z = (z ^ (z >> 15)) * 0x735A2D97u;
        return z ^ (z >> 15);
    }
    float nextf() { return static_cast<float>(next() * (1.0 / 4294967296.0)); }
};

float smoothstep(float e0, float e1, float x) {
    const float t = std::min(1.f, std::max(0.f, (x - e0) / (e1 - e0)));
    return t * t * (3.f - 2.f * t);
}

float clamp01(float x) { return std::min(1.f, std::max(0.f, x)); }

/// @brief World-space cell size of the input grid (x/z may differ).
float cellX(const RoadInput& in) { return in.gridW > 1 ? in.sizeX / (in.gridW - 1) : 1.f; }
float cellZ(const RoadInput& in) { return in.gridH > 1 ? in.sizeZ / (in.gridH - 1) : 1.f; }

/// @brief World XZ -> grid coords (float), clamped.
fuhgl::math::Vec2 worldToGrid(const RoadInput& in, float x, float z) {
    const float u = clamp01(x / in.sizeX + 0.5f) * (in.gridW - 1);
    const float v = clamp01(z / in.sizeZ + 0.5f) * (in.gridH - 1);
    return {u, v};
}

/// @brief Grid coords (int cell) -> world XZ of the cell center.
fuhgl::math::Vec2 gridToWorld(const RoadInput& in, int u, int v) {
    return {(static_cast<float>(u) / (in.gridW - 1) - 0.5f) * in.sizeX,
            (static_cast<float>(v) / (in.gridH - 1) - 0.5f) * in.sizeZ};
}

/// @brief World-space height (bilinear, clamped) from the normalized input heightmap.
float heightWorld(const RoadInput& in, float x, float z) {
    if (!in.heightmap || in.gridW < 2 || in.gridH < 2) return 0.f;
    const fuhgl::math::Vec2 g = worldToGrid(in, x, z);
    const int x0 = static_cast<int>(g.x), z0 = static_cast<int>(g.y);
    const int x1 = std::min(in.gridW - 1, x0 + 1), z1 = std::min(in.gridH - 1, z0 + 1);
    const float tx = g.x - x0, tz = g.y - z0;
    const auto& h = *in.heightmap;
    const float h00 = h[static_cast<std::size_t>(x0) + in.gridW * z0];
    const float h10 = h[static_cast<std::size_t>(x1) + in.gridW * z0];
    const float h01 = h[static_cast<std::size_t>(x0) + in.gridW * z1];
    const float h11 = h[static_cast<std::size_t>(x1) + in.gridW * z1];
    return ((h00 * (1.f - tx) + h10 * tx) * (1.f - tz) + (h01 * (1.f - tx) + h11 * tx) * tz) *
           in.heightScale;
}

/// @brief Terrain height that is never below the rendered terrain surface: the max of the
/// bilinear sample and both triangle splits of the grid cell (apps triangulate the heightmap
/// either way) — road ribbons placed on it cannot be pierced by the terrain mesh.
float heightConservative(const RoadInput& in, float x, float z) {
    if (!in.heightmap || in.gridW < 2 || in.gridH < 2) return 0.f;
    const fuhgl::math::Vec2 g = worldToGrid(in, x, z);
    const int x0 = std::min(in.gridW - 2, std::max(0, static_cast<int>(g.x)));
    const int z0 = std::min(in.gridH - 2, std::max(0, static_cast<int>(g.y)));
    const float tx = std::min(1.f, std::max(0.f, g.x - x0)), tz = std::min(1.f, std::max(0.f, g.y - z0));
    const auto& h = *in.heightmap;
    const float h00 = h[static_cast<std::size_t>(x0) + in.gridW * z0];
    const float h10 = h[static_cast<std::size_t>(x0 + 1) + in.gridW * z0];
    const float h01 = h[static_cast<std::size_t>(x0) + in.gridW * (z0 + 1)];
    const float h11 = h[static_cast<std::size_t>(x0 + 1) + in.gridW * (z0 + 1)];
    const float bil = (h00 * (1.f - tx) + h10 * tx) * (1.f - tz) + (h01 * (1.f - tx) + h11 * tx) * tz;
    // diagonal 00-11
    const float d1 = tx >= tz ? h00 + (h10 - h00) * tx + (h11 - h10) * tz : h00 + (h01 - h00) * tz + (h11 - h01) * tx;
    // diagonal 10-01
    const float d2 = tx + tz <= 1.f ? h00 + (h10 - h00) * tx + (h01 - h00) * tz
                                    : h11 + (h01 - h11) * (1.f - tx) + (h10 - h11) * (1.f - tz);
    return std::max(bil, std::max(d1, d2)) * in.heightScale;
}

/// @brief Small deterministic value noise in [0, 1) at world (x, z) (road surface variation).
float roadNoise(float x, float z, std::uint32_t salt) {
    auto hash = [&](int ix, int iz) {
        std::uint32_t h = static_cast<std::uint32_t>(ix) * 0x8DA6B343u ^ static_cast<std::uint32_t>(iz) * 0xD8163841u ^ salt;
        h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
        return static_cast<float>(h & 0xffffu) / 65536.f;
    };
    const float fx = std::floor(x), fz = std::floor(z);
    const int ix = static_cast<int>(fx), iz = static_cast<int>(fz);
    const float tx = x - fx, tz = z - fz;
    const float sx = tx * tx * (3.f - 2.f * tx), sz = tz * tz * (3.f - 2.f * tz);
    const float a = hash(ix, iz), b = hash(ix + 1, iz), c = hash(ix, iz + 1), d = hash(ix + 1, iz + 1);
    return (a * (1.f - sx) + b * sx) * (1.f - sz) + (c * (1.f - sx) + d * sx) * sz;
}

/// @brief Per-cell world slope (dh/dx) of the input heightmap — the A* slope cost reads it.
std::vector<float> slopeMapOf(const RoadInput& in) {
    std::vector<float> slope(static_cast<std::size_t>(in.gridW) * in.gridH, 0.f);
    if (!in.heightmap || in.gridW < 3 || in.gridH < 3) return slope;
    const float cx = cellX(in), cz = cellZ(in);
    const auto& h = *in.heightmap;
    auto at = [&](int x, int z) {
        x = std::min(in.gridW - 1, std::max(0, x));
        z = std::min(in.gridH - 1, std::max(0, z));
        return h[static_cast<std::size_t>(x) + in.gridW * z];
    };
    for (int z = 0; z < in.gridH; ++z)
        for (int x = 0; x < in.gridW; ++x) {
            const float gx = (at(x + 1, z) - at(x - 1, z)) * 0.5f * in.heightScale / cx;
            const float gz = (at(x, z + 1) - at(x, z - 1)) * 0.5f * in.heightScale / cz;
            slope[static_cast<std::size_t>(x) + in.gridW * z] = std::sqrt(gx * gx + gz * gz);
        }
    return slope;
}

/// @brief Critical slope of a road class (world dh/dx; 0.27 ~ 15 deg for carts/cars).
float critSlope(const RoadGenParams& p, RoadClass cls) {
    switch (cls) {
        case RoadClass::Highway: return p.critSlopeHighway;
        case RoadClass::Country: return p.critSlopeCountry;
        case RoadClass::Trail:   return p.critSlopeTrail;
    }
    return p.critSlopeTrail;
}

/// @brief Half width of the road corridor incl. shoulder (mask stamping + carving radius).
float halfWidth(const RoadGenParams& p, RoadClass cls) {
    switch (cls) {
        case RoadClass::Highway: return p.highwayWidth * 0.5f + p.shoulderWidth;
        case RoadClass::Country: return p.countryWidth * 0.5f;
        case RoadClass::Trail:   return p.trailWidth * 0.5f;
    }
    return p.trailWidth * 0.5f;
}

/// @brief Width override of a Country/Trail path (geo import), else 0.
float widthOverride(RoadClass cls, float width) {
    return (cls != RoadClass::Highway && width > 0.f) ? width * 0.5f : 0.f;
}

/// @brief Carriageway half width (profile extrusion) of a road class.
float roadHalfWidth(const RoadGenParams& p, RoadClass cls) {
    switch (cls) {
        case RoadClass::Highway: return p.highwayWidth * 0.5f;
        case RoadClass::Country: return p.countryWidth * 0.5f;
        case RoadClass::Trail:   return p.trailWidth * 0.5f;
    }
    return p.trailWidth * 0.5f;
}

/// @brief Minimum curve radius of a road class.
float minRadius(const RoadGenParams& p, RoadClass cls) {
    switch (cls) {
        case RoadClass::Highway: return p.minRadiusHighway;
        case RoadClass::Country: return p.minRadiusCountry;
        case RoadClass::Trail:   return p.minRadiusTrail;
    }
    return p.minRadiusTrail;
}

/// @brief Appends `src` transformed by `m` into `dst` (MeshData, 11 floats/vertex).
void appendTransformed(fuhgl::render::MeshData& dst, const fuhgl::render::MeshData& src,
                       const fuhgl::math::Mat4& m) {
    const fuhgl::math::Mat3 m3(m);
    const std::uint32_t base = static_cast<std::uint32_t>(dst.vertexCount());
    for (std::size_t i = 0; i < src.vertexCount(); ++i) {
        const float* v = &src.vertices[i * 11];
        const fuhgl::math::Vec4 p = m * fuhgl::math::Vec4{v[0], v[1], v[2], 1.f};
        const fuhgl::math::Vec3 n = fuhgl::math::normalize(m3 * fuhgl::math::Vec3{v[3], v[4], v[5]});
        dst.vertices.push_back(p.x); dst.vertices.push_back(p.y); dst.vertices.push_back(p.z);
        dst.vertices.push_back(n.x); dst.vertices.push_back(n.y); dst.vertices.push_back(n.z);
        for (int k = 6; k < 11; ++k) dst.vertices.push_back(v[k]);
    }
    for (const std::uint32_t idx : src.indices) dst.indices.push_back(base + idx);
}

/// @brief Shifts every vertex of `md` by `dy` (boxData is centered at the origin).
void shiftY(fuhgl::render::MeshData& md, float dy) {
    for (std::size_t i = 0; i < md.vertexCount(); ++i) md.vertices[i * 11 + 1] += dy;
}

void pushVertex(fuhgl::render::MeshData& md, const fuhgl::math::Vec3& p, const fuhgl::math::Vec3& n,
                const fuhgl::math::Vec3& c, float u, float v) {
    md.vertices.push_back(p.x); md.vertices.push_back(p.y); md.vertices.push_back(p.z);
    md.vertices.push_back(n.x); md.vertices.push_back(n.y); md.vertices.push_back(n.z);
    md.vertices.push_back(c.x); md.vertices.push_back(c.y); md.vertices.push_back(c.z);
    md.vertices.push_back(u); md.vertices.push_back(v);
}

/// @brief Circumradius of the triangle (a, b, c) — the curve radius through three points.
float circumRadius(const fuhgl::math::Vec2& a, const fuhgl::math::Vec2& b,
                   const fuhgl::math::Vec2& c) {
    const float la = dmath::hypot(b.x - c.x, b.y - c.y);
    const float lb = dmath::hypot(a.x - c.x, a.y - c.y);
    const float lc = dmath::hypot(a.x - b.x, a.y - b.y);
    const float area2 = std::fabs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
    if (area2 < 1e-9f) return 1e9f; // collinear -> straight
    return la * lb * lc / (2.f * area2);
}

/// @brief Biome code at a world position (nearest cell), -1 when no biome map is set.
/// Biome codes follow worldgen's Biome cast (4 Forest, 5 Jungle, 6 Taiga, 8 Rock, 9 Snow).
int biomeAt(const RoadInput& in, float x, float z) {
    if (!in.biome || in.biome->empty() || in.gridW < 1) return -1;
    const fuhgl::math::Vec2 g = worldToGrid(in, x, z);
    const std::size_t idx =
        static_cast<std::size_t>(std::min(g.x, in.gridW - 1.f)) +
        static_cast<std::size_t>(in.gridW) * static_cast<std::size_t>(std::min(g.y, in.gridH - 1.f));
    return (*in.biome)[std::min(idx, in.biome->size() - 1)];
}

/// @brief Surface color + uv scale per road class, modulated by the local biome
/// (mountains -> stone slabs, forest -> dirt, rich flatland highway -> asphalt/cobble).
/// `rut` darkens the wheel-rut vertices (wet mud / puddles after rain).
void roadClassStyle(RoadClass cls, int biome, bool rut, fuhgl::math::Vec3& color, float& uvScale,
                    Era era = Era::Modern, bool paved = false) {
    if (paved && cls != RoadClass::Highway) {
        // paved street: asphalt (modern), cobble (medieval), stone slabs (antique)
        if (era == Era::Modern)        { color = {0.13f, 0.13f, 0.14f}; uvScale = 0.25f; }
        else if (era == Era::Medieval) { color = {0.40f, 0.38f, 0.34f}; uvScale = 0.6f; }
        else                           { color = {0.58f, 0.55f, 0.48f}; uvScale = 0.35f; }
        return;
    }
    if (cls == RoadClass::Highway && era != Era::Modern) {
        // medieval: cobbled stone; antique: Roman via of large pale stone slabs
        if (era == Era::Medieval) { color = {0.40f, 0.38f, 0.34f}; uvScale = 0.6f; }
        else                      { color = {0.58f, 0.55f, 0.48f}; uvScale = 0.35f; }
        if (rut) color = color * 0.5f;
        return;
    }
    switch (cls) {
        case RoadClass::Highway:
            if (biome == 8 || biome == 9) { color = {0.42f, 0.41f, 0.38f}; uvScale = 0.5f; } // stone slabs
            else if (biome == 2)           { color = {0.50f, 0.46f, 0.38f}; uvScale = 0.5f; } // desert paving
            else                           { color = {0.10f, 0.10f, 0.11f}; uvScale = 0.25f; } // asphalt
            break;
        case RoadClass::Country:
            if (biome == 4 || biome == 5 || biome == 6) { color = {0.38f, 0.30f, 0.20f}; uvScale = 0.4f; } // forest dirt
            else                                        { color = {0.46f, 0.42f, 0.33f}; uvScale = 0.4f; } // gravel
            break;
        case RoadClass::Trail:
        default:
            color = {0.40f, 0.32f, 0.22f}; uvScale = 0.5f; // trodden earth
            break;
    }
    if (rut) color = color * 0.5f; // wheel ruts: dark + wet (puddles)
}

} // namespace

float roadPathHalfWidth(const RoadGenParams& p, const RoadPath& path) {
    const float o = widthOverride(path.cls, path.width);
    return o > 0.f ? o : roadHalfWidth(p, path.cls);
}

float roadCorridorHalfWidth(const RoadGenParams& p, const RoadPath& path) {
    const float o = widthOverride(path.cls, path.width);
    return o > 0.f ? o : halfWidth(p, path.cls);
}

float RoadPath::length() const {
    float len = 0.f;
    for (std::size_t i = 1; i < points.size(); ++i)
        len += dmath::hypot(points[i].x - points[i - 1].x, points[i].z - points[i - 1].z);
    return len;
}

float RoadNetwork::roadDistanceAt(float x, float z) const {
    if (dist.empty() || gridW < 2 || gridH < 2) return 1e9f;
    const float u = clamp01(x / sizeX + 0.5f) * (gridW - 1);
    const float v = clamp01(z / sizeZ + 0.5f) * (gridH - 1);
    const int x0 = static_cast<int>(u), z0 = static_cast<int>(v);
    const int x1 = std::min(gridW - 1, x0 + 1), z1 = std::min(gridH - 1, z0 + 1);
    const float tx = u - x0, tz = v - z0;
    const auto at = [&](int x, int zz) { return dist[static_cast<std::size_t>(x) + gridW * zz]; };
    return (at(x0, z0) * (1.f - tx) + at(x1, z0) * tx) * (1.f - tz) +
           (at(x0, z1) * (1.f - tx) + at(x1, z1) * tx) * tz;
}

std::vector<int> RoadGenerator::leastCostPath(const RoadInput& in, const RoadGenParams& p,
                                              RoadClass cls, fuhgl::math::Vec2 from,
                                              fuhgl::math::Vec2 to,
                                              const std::vector<float>& existingMask) {
    std::vector<int> empty;
    if (!in.heightmap || in.gridW < 2 || in.gridH < 2) return empty;
    const int gw = in.gridW, gh = in.gridH;
    const std::size_t n = static_cast<std::size_t>(gw) * gh;
    const auto& h = *in.heightmap;
    const float cell = (cellX(in) + cellZ(in)) * 0.5f;
    const float waterN = in.waterLevel;
    const float crit = critSlope(p, cls);
    const std::vector<float> slope = slopeMapOf(in);
    auto cellOf = [&](const fuhgl::math::Vec2& w) {
        const fuhgl::math::Vec2 g = worldToGrid(in, w.x, w.y);
        return static_cast<int>(std::min(g.x, gw - 1.001f)) +
               gw * static_cast<int>(std::min(g.y, gh - 1.001f));
    };
    const int start = cellOf(from), goal = cellOf(to);
    if (start == goal) return {start};
    const std::vector<float>* keepOut = in.keepOut && in.keepOut->size() == n ? in.keepOut : nullptr;
    const std::vector<unsigned char>* waterMask =
        in.waterMask && in.waterMask->size() == n ? in.waterMask : nullptr;

    // admissible heuristic: every step costs at least d * (1 - discount) per world unit
    const float disc = 1.f - p.existingRoadDiscount;
    auto heuristic = [&](int idx) {
        const int x = idx % gw, z = idx / gw;
        const int gx = goal % gw, gz = goal / gw;
        return dmath::hypot(static_cast<float>(x - gx), static_cast<float>(z - gz)) * cell * disc;
    };

    std::vector<float> gScore(n, std::numeric_limits<float>::infinity());
    std::vector<int> came(n, -1);
    std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>,
                        std::greater<std::pair<float, int>>> open;
    gScore[static_cast<std::size_t>(start)] = 0.f;
    open.push({heuristic(start), start});
    int expanded = 0;
    while (!open.empty() && expanded < p.maxExpand) {
        const std::pair<float, int> top = open.top();
        open.pop();
        const int cur = top.second;
        if (top.first > gScore[static_cast<std::size_t>(cur)] + heuristic(cur) + 1e-3f) continue;
        if (cur == goal) break;
        ++expanded;
        const int cx = cur % gw, cz = cur / gw;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dz) continue;
                const int nx = cx + dx, nz = cz + dz;
                if (nx < 0 || nz < 0 || nx >= gw || nz >= gh) continue;
                const int ni = nx + gw * nz;
                // keep-out (city plates, building pads): impassable except as the goal itself
                if (keepOut && ni != goal && (*keepOut)[static_cast<std::size_t>(ni)] >= 0.5f)
                    continue;
                const float d = cell * std::sqrt(static_cast<float>(dx * dx + dz * dz));
                const float sl = slope[static_cast<std::size_t>(ni)];
                float cost = d * (1.f + p.slopeWeight * sl * sl); // quadratic slope cost
                if (sl > crit) cost *= p.criticalPenalty;         // too steep -> switchback
                const float hv = h[static_cast<std::size_t>(ni)];
                if (hv < waterN) {
                    // water: ford (Furt) at shallow + narrow spots, otherwise bridge-costly
                    const float depth = waterN - hv;
                    const float fl = in.flow ? (*in.flow)[static_cast<std::size_t>(ni)] : 0.f;
                    cost = (depth <= p.fordMaxDepth && fl <= p.fordMaxFlow) ? d * p.fordCost
                                                                             : d * p.waterCost;
                } else if (waterMask && (*waterMask)[static_cast<std::size_t>(ni)]) {
                    cost = d * p.waterCost; // river / lake above the water level: bridge only
                } else {
                    float tf = 1.f;
                    const float fl = in.flow ? (*in.flow)[static_cast<std::size_t>(ni)] : 0.f;
                    if (fl > 0.55f && hv < waterN + 0.04f) tf = p.swampCost; // swamp
                    const fuhgl::math::Vec2 w = gridToWorld(in, nx, nz);
                    const int b = biomeAt(in, w.x, w.y);
                    if (b == 4 || b == 5 || b == 6) tf = std::max(tf, p.forestCost); // dense woods
                    else if (b == 8 || sl > 1.2f) tf = std::max(tf, p.rockCost);     // rock
                    cost *= tf;
                }
                if (!existingMask.empty()) {
                    const float m = existingMask[static_cast<std::size_t>(ni)];
                    cost *= 1.f - p.existingRoadDiscount * m; // merge into existing roads
                }
                const float ng = gScore[static_cast<std::size_t>(cur)] + cost;
                if (ng < gScore[static_cast<std::size_t>(ni)]) {
                    gScore[static_cast<std::size_t>(ni)] = ng;
                    came[static_cast<std::size_t>(ni)] = cur;
                    open.push({ng + heuristic(ni), ni});
                }
            }
    }
    if (goal != start && came[static_cast<std::size_t>(goal)] < 0) return empty;
    std::vector<int> path;
    for (int cur = goal; cur >= 0; cur = came[static_cast<std::size_t>(cur)])
        path.push_back(cur);
    std::reverse(path.begin(), path.end());
    return path;
}

std::vector<fuhgl::math::Vec2> RoadGenerator::smoothPath(
    const std::vector<fuhgl::math::Vec2>& raw, float step, float minR) {
    if (raw.size() < 3) return raw;
    // 1. Catmull-Rom resample at ~step spacing (endpoint tangents clamped)
    std::vector<fuhgl::math::Vec2> out;
    for (std::size_t i = 0; i + 1 < raw.size(); ++i) {
        const fuhgl::math::Vec2 p0 = raw[i > 0 ? i - 1 : 0];
        const fuhgl::math::Vec2 p1 = raw[i];
        const fuhgl::math::Vec2 p2 = raw[i + 1];
        const fuhgl::math::Vec2 p3 = raw[std::min(raw.size() - 1, i + 2)];
        const float segLen = dmath::hypot(p2.x - p1.x, p2.y - p1.y);
        const int slices = std::max(1, static_cast<int>(std::ceil(segLen / std::max(0.1f, step))));
        for (int s = 0; s < slices; ++s) {
            const float t = static_cast<float>(s) / slices;
            const float t2 = t * t, t3 = t2 * t;
            out.push_back({
                0.5f * ((2.f * p1.x) + (-p0.x + p2.x) * t +
                        (2.f * p0.x - 5.f * p1.x + 4.f * p2.x - p3.x) * t2 +
                        (-p0.x + 3.f * p1.x - 3.f * p2.x + p3.x) * t3),
                0.5f * ((2.f * p1.y) + (-p0.y + p2.y) * t +
                        (2.f * p0.y - 5.f * p1.y + 4.f * p2.y - p3.y) * t2 +
                        (-p0.y + 3.f * p1.y - 3.f * p2.y + p3.y) * t3)});
        }
    }
    out.push_back(raw.back());
    if (out.size() < 3) return out;
    // 2. minimum-curve-radius clamp: pull too-tight middle points toward the chord midpoint
    for (int pass = 0; pass < 8; ++pass) {
        bool changed = false;
        for (std::size_t i = 1; i + 1 < out.size(); ++i) {
            const float r = circumRadius(out[i - 1], out[i], out[i + 1]);
            if (r < minR) {
                const fuhgl::math::Vec2 mid{(out[i - 1].x + out[i + 1].x) * 0.5f,
                                            (out[i - 1].y + out[i + 1].y) * 0.5f};
                const float k = std::min(0.85f, 0.25f + 0.5f * (minR - r) / std::max(minR, 1e-3f));
                out[i] = {out[i].x + (mid.x - out[i].x) * k, out[i].y + (mid.y - out[i].y) * k};
                changed = true;
            }
        }
        if (!changed) break;
    }
    return out;
}

RoadNetwork RoadGenerator::generate(const RoadInput& in, const RoadGenParams& p) const {
    RoadNetwork net;
    net.gridW = in.gridW;
    net.gridH = in.gridH;
    net.sizeX = in.sizeX;
    net.sizeZ = in.sizeZ;
    net.heightScale = in.heightScale;
    net.waterLevel = in.waterLevel;
    const std::size_t n = static_cast<std::size_t>(in.gridW) * in.gridH;
    net.mask.assign(n, 0.f);
    net.rutMask.assign(n, 0.f);
    net.bridgeMask.assign(n, 0);
    net.dist.assign(n, 1e9f);
    if (!in.heightmap || in.gridW < 3 || in.gridH < 3 || (in.sites.empty() && in.fixedRoads.empty()))
        return net;
    const std::vector<unsigned char>* waterMask =
        in.waterMask && in.waterMask->size() == n ? in.waterMask : nullptr;

    Rng rng(p.seed);
    Noise noise(p.seed ^ 0xF4Au);
    const float cell = (cellX(in) + cellZ(in)) * 0.5f;
    const float step = std::max(0.8f, cell * 0.9f);
    std::vector<float> built(n, 0.f); // existing-road mask for the merge discount
    if (in.existingMask && in.existingMask->size() == n) built = *in.existingMask;

    // bridge flag per grid cell: roads cross water ONLY as a bridge/footbridge (deck above
    // the water level) — never as a sunken ford ribbon. Shallow/narrow spots (ford criteria)
    // only make the A* prefer them as bridge locations (cheap fordCost), the geometry is
    // always a bridge deck.
    auto isBridgeCell = [&](int idx) {
        return (*in.heightmap)[static_cast<std::size_t>(idx)] < in.waterLevel ||
               (waterMask && (*waterMask)[static_cast<std::size_t>(idx)]);
    };

    // stamps one path into the network (smoothed spline, bridge flags, masks): `raw` is the
    // world polyline, `rawBridge` its per-point bridge flags; `ravine` enables the dry-ravine
    // bridge detection (routed roads only — a given road keeps its own bridge flags)
    auto stampPath = [&](const std::vector<fuhgl::math::Vec2>& raw, const std::vector<char>& rawBridge,
                         RoadClass cls, int fromId, int toId, float curveRadius, bool ravine,
                         bool paved, float width) -> RoadPath& {
        const auto smooth = smoothPath(raw, step, curveRadius);
        RoadPath path;
        path.cls = cls;
        path.paved = paved;
        path.width = width;
        path.fromSite = fromId;
        path.toSite = toId;
        path.points.reserve(smooth.size());
        path.bridge.reserve(smooth.size());
        std::size_t rawIdx = 0;
        for (const auto& s : smooth) {
            path.points.push_back({s.x, heightWorld(in, s.x, s.y) + 0.02f, s.y});
            // nearest raw cell (the resample walks the raw polyline monotonically)
            while (rawIdx + 1 < raw.size() &&
                   dmath::hypot(s.x - raw[rawIdx + 1].x, s.y - raw[rawIdx + 1].y) <
                       dmath::hypot(s.x - raw[rawIdx].x, s.y - raw[rawIdx].y))
                ++rawIdx;
            path.bridge.push_back(rawBridge[rawIdx] ? 1 : 0);
        }
        // road mask: full strength on the corridor, noise-frayed at the rim (organic edges
        // for the terrain shader's edge blending + scatter suppression)
        const float hw = roadCorridorHalfWidth(p, path);
        const float radius = hw + p.blendMargin;
        const int cr = static_cast<int>(std::ceil(radius / cell)) + 1;
        for (const auto& pt : path.points) {
            const fuhgl::math::Vec2 gc = worldToGrid(in, pt.x, pt.z);
            const int cx = static_cast<int>(gc.x), cz = static_cast<int>(gc.y);
            for (int dz = -cr; dz <= cr; ++dz)
                for (int dx = -cr; dx <= cr; ++dx) {
                    const int x = cx + dx, z = cz + dz;
                    if (x < 0 || z < 0 || x >= in.gridW || z >= in.gridH) continue;
                    const std::size_t idx = static_cast<std::size_t>(x) + in.gridW * z;
                    const fuhgl::math::Vec2 w = gridToWorld(in, x, z);
                    const float d = dmath::hypot(w.x - pt.x, w.y - pt.z);
                    float m = 1.f - smoothstep(hw * 0.8f, radius, d);
                    if (m <= 0.f) continue;
                    if (m <= 0.85f) {
                        const float fr =
                            noise.simplex2(w.x * 0.35f + 3.7f, w.y * 0.35f + 9.1f) * 0.5f + 0.5f;
                        m *= 0.45f + 0.95f * fr;
                    }
                    net.mask[idx] = std::max(net.mask[idx], std::min(1.f, m));
                }
        }
        // rut mask: two strips at +-rutOffset of the centerline (country road / trail)
        if (cls != RoadClass::Highway && !paved) {
            const float rutOff = p.rutOffset * roadHalfWidth(p, cls);
            const float rutR = 0.45f;
            const int rr = static_cast<int>(std::ceil((rutOff + rutR) / cell)) + 1;
            for (std::size_t i = 0; i < path.points.size(); ++i) {
                const fuhgl::math::Vec3& a = path.points[i];
                const fuhgl::math::Vec3& b = path.points[std::min(i + 1, path.points.size() - 1)];
                float tx = b.x - a.x, tz = b.z - a.z;
                const float tl = dmath::hypot(tx, tz);
                if (tl < 1e-4f) continue;
                tx /= tl;
                tz /= tl;
                const float nx = -tz, nz = tx;
                for (int side = -1; side <= 1; side += 2) {
                    const float ox = a.x + nx * rutOff * side, oz = a.z + nz * rutOff * side;
                    const fuhgl::math::Vec2 gc = worldToGrid(in, ox, oz);
                    const int cx = static_cast<int>(gc.x), cz = static_cast<int>(gc.y);
                    for (int dz = -rr; dz <= rr; ++dz)
                        for (int dx = -rr; dx <= rr; ++dx) {
                            const int x = cx + dx, z = cz + dz;
                            if (x < 0 || z < 0 || x >= in.gridW || z >= in.gridH) continue;
                            const std::size_t idx = static_cast<std::size_t>(x) + in.gridW * z;
                            const fuhgl::math::Vec2 w = gridToWorld(in, x, z);
                            const float d = dmath::hypot(w.x - ox, w.y - oz);
                            net.rutMask[idx] =
                                std::max(net.rutMask[idx], 1.f - smoothstep(0.f, rutR, d));
                        }
                }
            }
        }
        // deep dry ravine (tiefer Tobel): a point far below the higher ground on BOTH sides
        // within the anchor-search window is also a bridge run — the road then crosses the
        // Schlucht on a deck instead of descending into it. Long runs without any water cell
        // are valley floors (the road follows the valley), not crossings -> unflagged again.
        if (ravine && p.bridges.ravineDepth > 0.f && path.points.size() > 2) {
            const int K = std::max(1, static_cast<int>(p.bridges.maxAnchorSearch / step));
            const float waterWorld = in.waterLevel * in.heightScale;
            const std::size_t np = path.points.size();
            for (std::size_t i = 1; i + 1 < np; ++i) {
                if (path.bridge[i]) continue;
                float hL = 0.f, hR = 0.f;
                for (std::size_t k = (i > static_cast<std::size_t>(K) ? i - K : 0); k <= i; ++k)
                    hL = std::max(hL, heightWorld(in, path.points[k].x, path.points[k].z));
                for (std::size_t k = i; k < np && k <= i + static_cast<std::size_t>(K); ++k)
                    hR = std::max(hR, heightWorld(in, path.points[k].x, path.points[k].z));
                if (heightWorld(in, path.points[i].x, path.points[i].z) <
                    std::min(hL, hR) - p.bridges.ravineDepth)
                    path.bridge[i] = 1;
            }
            std::size_t i2 = 0;
            while (i2 < np) {
                if (!path.bridge[i2]) { ++i2; continue; }
                const std::size_t a = i2;
                while (i2 < np && path.bridge[i2]) ++i2;
                bool hasWater = false;
                float runLen = 0.f;
                for (std::size_t k = a; k < i2; ++k) {
                    if (k > a)
                        runLen += dmath::hypot(path.points[k].x - path.points[k - 1].x,
                                                path.points[k].z - path.points[k - 1].z);
                    if (heightWorld(in, path.points[k].x, path.points[k].z) < waterWorld)
                        hasWater = true;
                }
                if (!hasWater && runLen > p.bridges.maxAnchorSearch * 2.f)
                    for (std::size_t k = a; k < i2; ++k) path.bridge[k] = 0;
            }
        }
        // bridge mask: path points over water that is too deep for a ford
        for (std::size_t i = 0; i < path.points.size(); ++i) {
            if (!path.bridge[i]) continue;
            const fuhgl::math::Vec2 gc = worldToGrid(in, path.points[i].x, path.points[i].z);
            const int x = static_cast<int>(gc.x), z = static_cast<int>(gc.y);
            if (x < 0 || z < 0 || x >= in.gridW || z >= in.gridH) continue;
            const std::size_t idx = static_cast<std::size_t>(x) + in.gridW * z;
            if (isBridgeCell(static_cast<int>(idx))) net.bridgeMask[idx] = 1;
        }
        // analyze the bridge runs: shore anchors, span, clearance, bridge type (BridgeGenerator)
        path.spans = BridgeGenerator::analyzeRuns(path, in, p);
        net.paths.push_back(std::move(path));
        return net.paths.back();
    };
    // the cells of a path become "existing" for the merge discount of the next paths
    auto markBuilt = [&](const std::vector<int>& cells) {
        for (int c : cells) {
            built[static_cast<std::size_t>(c)] = 1.f;
            const int x = c % in.gridW, z = c / in.gridW;
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx, nz = z + dz;
                    if (nx < 0 || nz < 0 || nx >= in.gridW || nz >= in.gridH) continue;
                    const std::size_t ni = static_cast<std::size_t>(nx) + in.gridW * nz;
                    built[ni] = std::max(built[ni], 0.5f);
                }
        }
    };
    // a routed A* path: cells -> world polyline with per-cell bridge flags
    auto addPath = [&](const std::vector<int>& cells, RoadClass cls, int fromId, int toId) {
        if (cells.size() < 2) return;
        std::vector<fuhgl::math::Vec2> raw;
        std::vector<char> rawBridge;
        raw.reserve(cells.size());
        rawBridge.reserve(cells.size());
        for (int c : cells) {
            raw.push_back(gridToWorld(in, c % in.gridW, c / in.gridW));
            rawBridge.push_back(isBridgeCell(c) ? 1 : 0);
        }
        stampPath(raw, rawBridge, cls, fromId, toId, minRadius(p, cls), true, false, 0.f);
        markBuilt(cells);
    };

    // --- hierarchy 0: given roads (geo import), kept as drawn ---
    for (const FixedRoad& fr : in.fixedRoads) {
        if (fr.points.size() < 2) continue;
        // densify to the spline step (a given road may have long straight segments)
        std::vector<fuhgl::math::Vec2> raw;
        std::vector<char> rawBridge;
        const bool flags = fr.bridge.size() == fr.points.size();
        for (std::size_t i = 0; i < fr.points.size(); ++i) {
            const char fi = flags ? fr.bridge[i] : 0;
            raw.push_back(fr.points[i]);
            rawBridge.push_back(fi);
            if (i + 1 == fr.points.size()) break;
            const fuhgl::math::Vec2 a = fr.points[i], b = fr.points[i + 1];
            const char fb = flags ? fr.bridge[i + 1] : 0;
            const int k = static_cast<int>(dmath::hypot(b.x - a.x, b.y - a.y) / step);
            for (int s = 1; s < k; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(k);
                raw.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
                rawBridge.push_back(fi && fb ? 1 : (t < 0.5f ? fi : fb));
            }
        }
        const RoadPath& path = stampPath(raw, rawBridge, fr.cls, -1, -1, 0.f, false, fr.paved, fr.width);
        std::vector<int> cells;
        for (const auto& pt : path.points) {
            const fuhgl::math::Vec2 gc = worldToGrid(in, pt.x, pt.z);
            const int x = static_cast<int>(gc.x + 0.5f), z = static_cast<int>(gc.y + 0.5f);
            if (x < 0 || z < 0 || x >= in.gridW || z >= in.gridH) continue;
            const int c = x + in.gridW * z;
            if (cells.empty() || cells.back() != c) cells.push_back(c);
        }
        markBuilt(cells);
    }

    // --- hierarchy 1: highways between the major sites (Prim MST over euclidean distance) ---
    std::vector<RoadSite> sites = in.sites;
    std::stable_sort(sites.begin(), sites.end(), // phase 17: equal importance keeps the input order
                     [](const RoadSite& a, const RoadSite& b) { return a.importance > b.importance; });
    std::vector<int> majors; // indexes into `sites`
    for (std::size_t i = 0; i < sites.size(); ++i)
        if (sites[i].importance >= p.highwayMinImportance) majors.push_back(static_cast<int>(i));
    if (majors.size() < 2 && sites.size() >= 2) majors = {0, 1}; // promote the top two
    std::vector<char> inNet(sites.size(), 0);
    if (majors.size() >= 2) {
        std::vector<char> done(sites.size(), 0);
        done[static_cast<std::size_t>(majors[0])] = 1;
        inNet[static_cast<std::size_t>(majors[0])] = 1;
        for (std::size_t e = 1; e < majors.size(); ++e) {
            int bestFrom = -1, bestTo = -1;
            float bestD = 1e9f;
            for (const int m : majors)
                if (done[static_cast<std::size_t>(m)])
                    for (const int m2 : majors)
                        if (!done[static_cast<std::size_t>(m2)]) {
                            const float d = dmath::hypot(sites[m].pos.x - sites[m2].pos.x,
                                                          sites[m].pos.y - sites[m2].pos.y);
                            if (d < bestD) { bestD = d; bestFrom = m; bestTo = m2; }
                        }
            if (bestFrom < 0) break;
            const auto cells = leastCostPath(in, p, RoadClass::Highway, sites[bestFrom].pos,
                                             sites[bestTo].pos, built);
            addPath(cells, RoadClass::Highway, sites[bestFrom].id, sites[bestTo].id);
            done[static_cast<std::size_t>(bestTo)] = 1;
            inNet[static_cast<std::size_t>(bestTo)] = 1;
        }
    }
    // --- hierarchy 2: country roads — every remaining site to the nearest connected site ---
    for (std::size_t i = 0; i < sites.size(); ++i) {
        if (inNet[i]) continue;
        int bestTo = -1;
        float bestD = 1e9f;
        for (std::size_t j = 0; j < sites.size(); ++j) {
            if (!inNet[j] || j == i) continue;
            const float d = dmath::hypot(sites[i].pos.x - sites[j].pos.x,
                                          sites[i].pos.y - sites[j].pos.y);
            if (d < bestD) { bestD = d; bestTo = static_cast<int>(j); }
        }
        if (bestTo < 0 && sites.size() >= 2) bestTo = static_cast<int>(i == 0 ? 1 : 0);
        if (bestTo < 0) break;
        const auto cells = leastCostPath(in, p, RoadClass::Country, sites[i].pos,
                                         sites[static_cast<std::size_t>(bestTo)].pos, built);
        addPath(cells, RoadClass::Country, sites[i].id, sites[bestTo].id);
        inNet[i] = 1;
    }
    // --- hierarchy 3: desire paths — each site to random nearby land POIs ---
    for (const auto& s : sites) {
        for (int k = 0; k < p.desirePathsPerSite; ++k) {
            const float ang = rng.nextf() * 2.f * fuhgl::math::kPi;
            const float len = p.desirePathMinLen +
                              rng.nextf() * (p.desirePathMaxLen - p.desirePathMinLen);
            const fuhgl::math::Vec2 target{s.pos.x + dmath::cos(ang) * len,
                                           s.pos.y + dmath::sin(ang) * len};
            const fuhgl::math::Vec2 g = worldToGrid(in, target.x, target.y);
            if (g.x < 1.f || g.y < 1.f || g.x > in.gridW - 2.f || g.y > in.gridH - 2.f) continue;
            const std::size_t ti =
                static_cast<std::size_t>(g.x) + in.gridW * static_cast<std::size_t>(g.y);
            if ((*in.heightmap)[ti] < in.waterLevel + 0.02f) continue; // target must be land
            if (waterMask && (*waterMask)[ti]) continue;
            if (in.keepOut && in.keepOut->size() == n && (*in.keepOut)[ti] >= 0.5f) continue;     // never into a city plate
            const auto cells = leastCostPath(in, p, RoadClass::Trail, s.pos, target, built);
            addPath(cells, RoadClass::Trail, s.id, -1);
        }
    }

    // --- distance field: multi-source Dijkstra from the road centerlines (world units) ---
    {
        const float cx = cellX(in), cz = cellZ(in);
        std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>,
                            std::greater<std::pair<float, int>>> open;
        for (std::size_t i = 0; i < n; ++i)
            if (net.mask[i] > 0.85f) {
                net.dist[i] = 0.f;
                open.push({0.f, static_cast<int>(i)});
            }
        while (!open.empty()) {
            const std::pair<float, int> top = open.top();
            open.pop();
            const float d = top.first;
            const int cur = top.second;
            if (d > net.dist[static_cast<std::size_t>(cur)] + 1e-4f) continue;
            const int x = cur % in.gridW, z = cur / in.gridW;
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dz) continue;
                    const int nx = x + dx, nz = z + dz;
                    if (nx < 0 || nz < 0 || nx >= in.gridW || nz >= in.gridH) continue;
                    const int ni = nx + in.gridW * nz;
                    const float stepLen =
                        (dx && dz) ? 1.41421356f * (cx + cz) * 0.5f : (dx ? cx : cz);
                    const float nd = d + stepLen;
                    if (nd < net.dist[static_cast<std::size_t>(ni)]) {
                        net.dist[static_cast<std::size_t>(ni)] = nd;
                        open.push({nd, ni});
                    }
                }
        }
    }
    return net;
}

void RoadGenerator::carveTerrain(std::vector<float>& heightmap, const RoadNetwork& net,
                                 const RoadGenParams& p) const {
    if (heightmap.empty() || net.gridW < 3 || net.paths.empty() || net.heightScale <= 0.f) return;
    const int gw = net.gridW, gh = net.gridH;
    const float cx = net.sizeX / (gw - 1), cz = net.sizeZ / (gh - 1);
    const float cell = (cx + cz) * 0.5f;
    for (const RoadPath& path : net.paths) {
        const float hw = roadCorridorHalfWidth(p, path);
        const float radius = hw + p.blendMargin;
        const int cr = static_cast<int>(std::ceil(radius / cell)) + 1;
        const float roadNorm = 1.f / net.heightScale; // world y -> normalized sample
        for (std::size_t pi = 0; pi < path.points.size(); ++pi) {
            if (path.bridge[pi]) continue; // bridge decks fly over the gap — no bench under them
            const auto& pt = path.points[pi];
            const float roadH = pt.y * roadNorm; // normalized centerline height of the bench
            const fuhgl::math::Vec2 gc =
                {clamp01(pt.x / net.sizeX + 0.5f) * (gw - 1), clamp01(pt.z / net.sizeZ + 0.5f) * (gh - 1)};
            const int ccx = static_cast<int>(gc.x), ccz = static_cast<int>(gc.y);
            for (int dz = -cr; dz <= cr; ++dz)
                for (int dx = -cr; dx <= cr; ++dx) {
                    const int x = ccx + dx, z = ccz + dz;
                    // never touch the outermost ring (island falloff) or water (bridges cross it)
                    if (x <= 0 || z <= 0 || x >= gw - 1 || z >= gh - 1) continue;
                    const std::size_t idx = static_cast<std::size_t>(x) + gw * z;
                    float& h = heightmap[idx];
                    if (h < net.waterLevel) continue;
                    const float wx = (static_cast<float>(x) / (gw - 1) - 0.5f) * net.sizeX;
                    const float wz = (static_cast<float>(z) / (gh - 1) - 0.5f) * net.sizeZ;
                    const float d = dmath::hypot(wx - pt.x, wz - pt.z);
                    // full bench under the whole ribbon (+0.3 m), soft blend beyond: the road
                    // sits on a level cross-section instead of fighting the slope at its edges
                    const float m = 1.f - smoothstep(hw + 0.3f, radius, d);
                    if (m <= 0.f) continue;
                    const float dh = h - roadH;
                    if (dh > 0.002f) {
                        // uphill side: cut the bench into the slope (Hanganschnitt)
                        h -= std::min(dh, p.benchCut * roadNorm) * m;
                    } else if (dh < -0.002f) {
                        // downhill side: fill the embankment (Damm)
                        h += std::min(-dh, p.embankment * roadNorm) * m;
                    }
                    h = clamp01(h);
                }
        }
    }
    // bridge heads: blend the shore terrain smoothly up to the deck approach height
    // (Terrain-Aufschüttung, no edges/gaps at the abutments) — water + border ring untouched
    BridgeGenerator::blendShoreTerrain(heightmap, net, p);
}

void RoadGenerator::buildGeometry(RoadNetwork& net, const RoadInput& in,
                                  const RoadGenParams& p) const {
    if (!in.heightmap || in.gridW < 2 || in.gridH < 2) return;
    Rng rng(p.seed ^ 0xBEEFu);
    const fuhgl::math::Vec3 up{0.f, 1.f, 0.f};
    const std::size_t maxProps = 400;

    // cross-section profiles per class: (t in [-1,1] across the half width, y offset, isRut)
    struct ProfPt { float t, y; bool rut; };
    auto profileOf = [&](RoadClass cls, bool paved) {
        std::vector<ProfPt> prof;
        if (paved && cls != RoadClass::Highway) {
            // paved street: crowned surface edge to edge (no shoulders, no ruts)
            const float ts[5] = {-1.f, -0.5f, 0.f, 0.5f, 1.f};
            const float ys[5] = {-0.01f, p.crownHeight * 0.75f, p.crownHeight, p.crownHeight * 0.75f, -0.01f};
            for (int i = 0; i < 5; ++i) prof.push_back({ts[i], ys[i], false});
        } else if (cls == RoadClass::Highway) {
            // crowned carriageway (rain runs off) + shoulders + drainage ditches
            const float car = p.highwayWidth * 0.5f / halfWidth(p, cls); // carriageway fraction of t
            const float pts[7] = {-1.f, -car, -car * 0.5f, 0.f, car * 0.5f, car, 1.f};
            const float ys[7] = {-0.07f, -0.02f, p.crownHeight * 0.75f, p.crownHeight,
                                 p.crownHeight * 0.75f, -0.02f, -0.07f};
            for (int i = 0; i < 7; ++i) prof.push_back({pts[i], ys[i], false});
        } else if (cls == RoadClass::Country) {
            // two wheel ruts + grass ridge in the middle
            prof.push_back({-1.f, 0.f, false});
            prof.push_back({-p.rutOffset, -p.rutDepth, true});
            prof.push_back({0.f, 0.035f, false});
            prof.push_back({p.rutOffset, -p.rutDepth, true});
            prof.push_back({1.f, 0.f, false});
        } else {
            // trail: one narrow trodden depression
            prof.push_back({-1.f, 0.f, false});
            prof.push_back({0.f, -0.05f, true});
            prof.push_back({1.f, 0.f, false});
        }
        return prof;
    };

    for (RoadPath& path : net.paths) {
        if (path.points.size() < 2) continue;
        const std::vector<ProfPt> prof = profileOf(path.cls, path.paved);
        const float hw = roadCorridorHalfWidth(p, path); // highway: carriageway + shoulders (profile fractions)
        // refresh the path heights to the (possibly carved) terrain so the road sits on the bench
        for (auto& pt : path.points) pt.y = heightWorld(in, pt.x, pt.z) + 0.07f; // ribbon rides above the terrain mesh (no z-fighting)
        // points inside an analyzed bridge span [first..last] are built by BridgeGenerator
        // (deck slab + substructure + abutments) — the road ribbon skips them
        std::vector<char> inSpan(path.points.size(), 0);
        for (const BridgeSpan& span : path.spans)
            for (std::size_t k = span.first; k <= span.last && k < path.points.size(); ++k)
                inSpan[k] = 1;
        // --- extrusion (quality pass): dense stations along the spline (<= half a terrain
        // cell), dense columns across (<= 0.5 m), every vertex on the conservative terrain
        // height (never pierced by the terrain mesh), skirts that tuck the ribbon edges under
        // the ground, terrain-following normals, along/across UVs and per-vertex wear noise.
        const float cellW = std::min(cellX(in), cellZ(in));
        const float maxStep = std::max(0.35f, cellW * 0.5f);
        // class bias above the terrain: crossing ribbons of different classes never z-fight
        const float lift = path.cls == RoadClass::Highway ? 0.10f : (path.cls == RoadClass::Country ? 0.085f : 0.07f);
        // dense cross columns (t, y, rut) + skirt columns at both sides
        struct Col { float t, y; bool rut; bool skirt; };
        std::vector<Col> cols;
        // skirts hang straight down from the ribbon edges (same XZ): they close the gap to the
        // terrain on cross slopes but never reach outward (over water they would show as aprons)
        const float skirtT = 1.f;
        cols.push_back({-skirtT, 0.f, false, true});
        for (std::size_t k = 0; k + 1 < prof.size(); ++k) {
            const ProfPt& a = prof[k];
            const ProfPt& b = prof[k + 1];
            const int sub = std::max(1, static_cast<int>(std::ceil((b.t - a.t) * hw / 0.5f)));
            for (int j = 0; j < sub; ++j) {
                const float f = static_cast<float>(j) / sub;
                cols.push_back({a.t + (b.t - a.t) * f, a.y + (b.y - a.y) * f, f < 0.5f ? a.rut : b.rut, false});
            }
        }
        cols.push_back({prof.back().t, prof.back().y, prof.back().rut, false});
        cols.push_back({skirtT, 0.f, false, true});
        const bool worn = p.wornEdge > 0.f && p.era != Era::Modern && path.cls != RoadClass::Highway;
        const float reach = worn ? 1.f + p.wornEdge / hw : 1.f; // of t
        if (worn) { // no skirts: two more columns on either side
            cols.erase(cols.begin());
            cols.pop_back();
            for (const float share : {0.5f, 1.f}) {
                const float t = 1.f + (reach - 1.f) * share;
                cols.insert(cols.begin(), {-t, cols.front().y, false, false});
                cols.push_back({t, cols.back().y, false, false});
            }
        }
        const std::uint32_t ncols = static_cast<std::uint32_t>(cols.size());
        // stations: subdivide every road segment (span points excluded)
        struct Station { fuhgl::math::Vec3 c; float tx, tz, s; bool link; };
        std::vector<Station> st;
        float arc = 0.f;
        auto tangentAt = [&](std::size_t i, float& tx, float& tz) {
            const fuhgl::math::Vec3& prev = path.points[(i > 0 ? i - 1 : 0)];
            const fuhgl::math::Vec3& next = path.points[std::min(i + 1, path.points.size() - 1)];
            tx = next.x - prev.x;
            tz = next.z - prev.z;
            const float tl = dmath::hypot(tx, tz);
            if (tl > 1e-4f) { tx /= tl; tz /= tl; }
        };
        for (std::size_t i = 0; i < path.points.size(); ++i) {
            if (inSpan[i]) continue;
            float tx0, tz0;
            tangentAt(i, tx0, tz0);
            const bool linkPrev = !st.empty() && i > 0 && !inSpan[i - 1];
            st.push_back({path.points[i], tx0, tz0, arc, linkPrev});
            if (i + 1 >= path.points.size() || inSpan[i + 1]) continue;
            const fuhgl::math::Vec3& a = path.points[i];
            const fuhgl::math::Vec3& b = path.points[i + 1];
            const float len = dmath::hypot(b.x - a.x, b.z - a.z);
            float tx1, tz1;
            tangentAt(i + 1, tx1, tz1);
            const int sub = std::max(1, static_cast<int>(std::ceil(len / maxStep)));
            for (int j = 1; j < sub; ++j) {
                const float f = static_cast<float>(j) / sub;
                float tx = tx0 + (tx1 - tx0) * f, tz = tz0 + (tz1 - tz0) * f;
                const float tl = dmath::hypot(tx, tz);
                if (tl > 1e-4f) { tx /= tl; tz /= tl; }
                st.push_back({a + (b - a) * f, tx, tz, arc + len * f, true});
            }
            arc += len;
        }
        // How much of a worn surface is left: it thins out at the edges, where a track ends, in potholes and on the
        // grass ridge between the wheels.
        const auto coverAt = [&](float t, float x, float z, float s, float& hole) {
            const float side = std::fabs(t), n = roadNoise(x * 0.55f, z * 0.55f, 0x61u), fine = roadNoise(x * 1.7f, z * 1.7f, 0x62u);
            float cover = 1.f - smoothstep(0.66f, reach, side + 0.62f * (n - 0.5f) + 0.4f * (fine - 0.5f));
            const float broken = 0.72f * roadNoise(x * 0.21f, z * 0.21f, 0x63u) + 0.28f * roadNoise(x * 0.9f, z * 0.9f, 0x64u);
            hole = p.potholes * smoothstep(0.60f, 0.74f, broken);
            hole *= cover > 0.7f ? 1.f : 0.f;
            if (path.paved) return cover * (1.f - 0.85f * hole);
            cover *= 1.f - 0.6f * hole;
            cover *= 1.f - 0.68f * (1.f - smoothstep(0.05f, 0.34f, side)) * smoothstep(0.25f, 0.6f, n);
            return cover * smoothstep(0.f, 2.6f, std::min(s, arc - s));
        };
        const fuhgl::math::Vec3 verge{0.24f, 0.21f, 0.15f}; // worn earth under the skirt
        std::uint32_t prevBase = 0;
        for (std::size_t si = 0; si < st.size(); ++si) {
            const Station& sta = st[si];
            const float nx = -sta.tz, nz = sta.tx; // left normal in XZ
            const std::uint32_t base = static_cast<std::uint32_t>(net.roadMesh.vertexCount());
            const int b = biomeAt(in, sta.c.x, sta.c.z);
            for (const Col& cc : cols) {
                fuhgl::math::Vec3 col;
                float uvScale = 0.4f;
                roadClassStyle(path.cls, b, cc.rut, col, uvScale, p.era, path.paved);
                // highway shoulders (beyond the carriageway): gravel
                if (path.cls == RoadClass::Highway && std::fabs(cc.t) > p.highwayWidth * 0.5f / hw + 1e-3f && !cc.skirt)
                    col = {0.36f, 0.34f, 0.30f};
                float off = cc.t * hw;
                float cover = 1.f, hole = 0.f;
                const bool oldStreet = p.era == Era::Medieval && path.paved && path.cls != RoadClass::Highway;
                if (oldStreet) {
                    // hand-laid street: the edge wanders, only inwards, so it stays on its bench
                    const float side = cc.t < 0.f ? 17.f : 91.f, wander = std::min(0.9f, hw * 0.3f);
                    const float ex = sta.c.x + side, ez = sta.c.z - side;
                    off *= 1.f - std::fabs(cc.t) * wander / hw * (0.65f * roadNoise(ex * 0.3f, ez * 0.3f, 0x3Bu) + 0.35f * roadNoise(ex * 1.4f, ez * 1.4f, 0x3Cu));
                }
                const float px = sta.c.x + nx * off, pz = sta.c.z + nz * off;
                // wear: low-frequency patches + fine grain (deterministic in world space)
                const float n = roadNoise(px * 0.45f, pz * 0.45f, 0x51u) * 0.6f + roadNoise(px * 2.3f, pz * 2.3f, 0x77u) * 0.4f;
                col = col * (0.86f + 0.28f * n);
                if (worn) cover = coverAt(cc.t, px, pz, sta.s, hole);
                else if (oldStreet && std::fabs(cc.t) > 0.999f) col = col * 0.6f; // dirty gutter
                float y;
                if (cc.skirt) {
                    const float edgeY = heightConservative(in, px, pz) + lift;
                    y = std::min(heightWorld(in, px, pz) - 0.1f, edgeY - 0.3f); // tuck under the terrain
                    col = verge;
                } else if (worn) { // in the ground, not on it; stones lie over the earth of a track that joins them
                    y = heightConservative(in, px, pz) + std::max((path.paved ? 0.045f : 0.022f) + cc.y * 0.45f - 0.05f * hole, path.paved ? 0.03f : 0.012f);
                } else {
                    // ruts/ditches dip into the ribbon but never below the terrain surface
                    y = heightConservative(in, px, pz) + std::max(lift + cc.y, 0.03f);
                }
                // terrain-following normal (central differences of the terrain)
                const float e = 0.5f;
                const float dx = heightWorld(in, px + e, pz) - heightWorld(in, px - e, pz);
                const float dz = heightWorld(in, px, pz + e) - heightWorld(in, px, pz - e);
                const fuhgl::math::Vec3 nrm = fuhgl::math::normalize({-dx, 2.f * e, -dz});
                if (worn) pushVertex(net.roadMesh, {px, y, pz}, nrm, col, cover, (path.paved ? 1.f : 0.f) + (path.paved ? -0.4f : 0.4f) * hole);
                else if (p.wornEdge > 0.f && p.era != Era::Modern) pushVertex(net.roadMesh, {px, y, pz}, nrm, col, 1.f, 1.f); // a highway stays whole, in the same UVs
                else pushVertex(net.roadMesh, {px, y, pz}, nrm, col, off * uvScale, sta.s * uvScale);
            }
            if (sta.link && si > 0)
                for (std::uint32_t k = 0; k + 1 < ncols; ++k) {
                    const std::uint32_t a0 = prevBase + k, a1 = prevBase + k + 1, b0 = base + k, b1 = base + k + 1;
                    net.roadMesh.indices.insert(net.roadMesh.indices.end(), {a0, a1, b0, a1, b1, b0});
                }
            prevBase = base;
        }
        // highway lane markings: dashed centre line + continuous edge lines (thin raised strips)
        if (path.cls == RoadClass::Highway && p.era == Era::Modern && st.size() > 1) {
            const float carHalf = p.highwayWidth * 0.5f;
            const fuhgl::math::Vec3 paint{0.82f, 0.80f, 0.72f};
            auto strip = [&](float offC, float halfW, bool dashed) {
                for (std::size_t si = 1; si < st.size(); ++si) {
                    if (!st[si].link) continue;
                    const Station& a = st[si - 1];
                    const Station& c = st[si];
                    if (dashed && std::fmod(0.5f * (a.s + c.s), 6.f) > 3.f) continue; // 3 m dash, 3 m gap
                    const std::uint32_t base = static_cast<std::uint32_t>(net.roadMesh.vertexCount());
                    for (const Station* q : {&a, &c})
                        for (int sgn = -1; sgn <= 1; sgn += 2) {
                            const float off = offC + sgn * halfW;
                            const float px = q->c.x - q->tz * off, pz = q->c.z + q->tx * off;
                            // centre of the crowned carriageway is p.crownHeight higher
                            const float crown = p.crownHeight * (1.f - std::min(1.f, std::fabs(off) / carHalf));
                            const float y = heightConservative(in, px, pz) + lift + crown + 0.012f;
                            pushVertex(net.roadMesh, {px, y, pz}, up, paint, 0.f, 0.f);
                        }
                    net.roadMesh.indices.insert(net.roadMesh.indices.end(),
                                                {base, base + 1, base + 2, base + 1, base + 3, base + 2});
                }
            };
            strip(0.f, 0.07f, true);
            strip(carHalf - 0.25f, 0.06f, false);
            strip(-(carHalf - 0.25f), 0.06f, false);
        }
        // bridge spans: deck (Bordsteine/Rinnen/Brüstungen) + Unterbau (Bögen/Fachwerk/Kettenlinie)
        // + Pfeiler per Raycast bis auf den Grund + Widerlager + Eingangs-Props
        BridgeGenerator bridgeGen;
        for (const BridgeSpan& span : path.spans)
            bridgeGen.buildSpan(net.bridgeMesh, net.props, path, in, p, span,
                                p.seed ^ 0xB21D6Eu ^ static_cast<std::uint32_t>(span.first));

        // --- props along the spline (milestones / lanterns / guard walls) ---
        float sinceMilestone = 0.f, sinceLantern = 0.f;
        int wallEvery = 0;
        for (std::size_t i = 0; i < path.points.size(); ++i) {
            if (net.props.size() >= maxProps) break;
            const fuhgl::math::Vec3& c = path.points[i];
            const fuhgl::math::Vec3& prev = path.points[(i > 0 ? i - 1 : 0)];
            const fuhgl::math::Vec3& next =
                path.points[std::min(i + 1, path.points.size() - 1)];
            float tx = next.x - prev.x, tz = next.z - prev.z;
            const float tl = dmath::hypot(tx, tz);
            if (tl > 1e-4f) { tx /= tl; tz /= tl; }
            const float nx = -tz, nz = tx;
            const float segLen = dmath::hypot(c.x - prev.x, c.z - prev.z);
            const bool nearSite = std::any_of(
                in.sites.begin(), in.sites.end(), [&](const RoadSite& s) {
                    return dmath::hypot(s.pos.x - c.x, s.pos.y - c.z) < p.lanternRadius;
                });
            const float hwFull = roadCorridorHalfWidth(p, path);
            const bool onBridge = inSpan[i] != 0; // bridge entrances get their own props (buildSpan)
            // milestone (Meilenstein) every milestoneEvery on highway/country
            if (path.cls != RoadClass::Trail && !path.paved && !onBridge) {
                sinceMilestone += segLen;
                if (sinceMilestone >= p.milestoneEvery) {
                    sinceMilestone = 0.f;
                    const float side = (rng.nextf() < 0.5f) ? -1.f : 1.f;
                    const float j = 1.f + (rng.nextf() - 0.5f) * 2.f * p.propJitter;
                    RoadProp prop;
                    prop.kind = RoadProp::Kind::Milestone;
                    const float ox = c.x + nx * side * (hwFull + 0.5f) * j;
                    const float oz = c.z + nz * side * (hwFull + 0.5f) * j;
                    prop.position = {ox, heightWorld(in, ox, oz), oz};
                    prop.rotY = dmath::atan2(tx, tz);
                    fuhgl::render::MeshData body =
                        fuhgl::render::shapes::boxData({0.13f, 0.45f, 0.13f}, {0.55f, 0.54f, 0.50f});
                    shiftY(body, 0.45f);
                    fuhgl::render::MeshData cap =
                        fuhgl::render::shapes::boxData({0.17f, 0.07f, 0.17f}, {0.62f, 0.60f, 0.55f});
                    shiftY(cap, 0.93f);
                    appendTransformed(prop.mesh, body, fuhgl::math::Mat4());
                    appendTransformed(prop.mesh, cap, fuhgl::math::Mat4());
                    net.props.push_back(std::move(prop));
                }
            }
            // lantern (Laterne) near settlements on highway/country
            if ((path.cls != RoadClass::Trail) && !onBridge && nearSite) {
                sinceLantern += segLen;
                if (sinceLantern >= p.lanternEvery) {
                    sinceLantern = 0.f;
                    const float side = (rng.nextf() < 0.5f) ? -1.f : 1.f;
                    const float j = 1.f + (rng.nextf() - 0.5f) * 2.f * p.propJitter;
                    RoadProp prop;
                    prop.kind = RoadProp::Kind::Lantern;
                    const float ox = c.x + nx * side * (hwFull + 0.4f) * j;
                    const float oz = c.z + nz * side * (hwFull + 0.4f) * j;
                    prop.position = {ox, heightWorld(in, ox, oz), oz};
                    prop.rotY = dmath::atan2(tx, tz);
                    // modern: steel lamp post; medieval / antique: wooden torch post with an
                    // iron basket (no street lighting before the modern era)
                    const bool torch = p.era != Era::Modern;
                    fuhgl::render::MeshData pole = torch
                        ? fuhgl::render::shapes::boxData({0.07f, 0.9f, 0.07f}, {0.30f, 0.21f, 0.13f})
                        : fuhgl::render::shapes::boxData({0.05f, 1.15f, 0.05f}, {0.12f, 0.12f, 0.13f});
                    shiftY(pole, torch ? 0.9f : 1.15f);
                    fuhgl::render::MeshData head = torch
                        ? fuhgl::render::shapes::boxData({0.11f, 0.12f, 0.11f}, {0.18f, 0.17f, 0.16f})
                        : fuhgl::render::shapes::boxData({0.13f, 0.09f, 0.13f}, {0.95f, 0.82f, 0.45f});
                    shiftY(head, torch ? 1.86f : 2.34f);
                    if (torch) {
                        fuhgl::render::MeshData flame =
                            fuhgl::render::shapes::boxData({0.07f, 0.12f, 0.07f}, {1.0f, 0.55f, 0.15f});
                        shiftY(flame, 2.05f);
                        appendTransformed(prop.mesh, flame, fuhgl::math::Mat4());
                    }
                    appendTransformed(prop.mesh, pole, fuhgl::math::Mat4());
                    appendTransformed(prop.mesh, head, fuhgl::math::Mat4());
                    net.props.push_back(std::move(prop));
                }
            }
            // guard wall (Steinmauer) where the ground drops steeply at the road edge
            if (++wallEvery >= 3 && !onBridge) {
                wallEvery = 0;
                for (int side = -1; side <= 1; side += 2) {
                    if (net.props.size() >= maxProps) break;
                    const float ox = c.x + nx * side * (hwFull + 1.1f);
                    const float oz = c.z + nz * side * (hwFull + 1.1f);
                    const float hEdge = heightWorld(in, ox, oz);
                    if (c.y - hEdge > p.wallMinDrop) {
                        RoadProp prop;
                        prop.kind = RoadProp::Kind::Wall;
                        prop.position = {c.x + nx * side * (hwFull + 0.45f),
                                         std::min(hEdge, c.y) + 0.15f,
                                         c.z + nz * side * (hwFull + 0.45f)};
                        prop.rotY = dmath::atan2(tx, tz);
                        const float len = std::max(0.8f, segLen * 3.f);
                        fuhgl::render::MeshData wall =
                            fuhgl::render::shapes::boxData({0.16f, 0.18f, len * 0.5f},
                                                           {0.48f, 0.47f, 0.44f});
                        appendTransformed(prop.mesh, wall, fuhgl::math::Mat4());
                        net.props.push_back(std::move(prop));
                        break;
                    }
                }
            }
        }
    }

    // --- way signs (Wegweiser) at junctions: closest sample pair of two different paths ---
    {
        int signs = 0;
        const int maxSigns = 16;
        for (std::size_t a = 0; a < net.paths.size() && signs < maxSigns; ++a)
            for (std::size_t b = a + 1; b < net.paths.size() && signs < maxSigns; ++b) {
                float bestD = 2.2f;
                fuhgl::math::Vec3 best{0.f, 0.f, 0.f};
                bool found = false;
                for (const auto& pa : net.paths[a].points)
                    for (const auto& pb : net.paths[b].points) {
                        const float d = dmath::hypot(pa.x - pb.x, pa.z - pb.z);
                        if (d < bestD) {
                            bestD = d;
                            best = {(pa.x + pb.x) * 0.5f, std::max(pa.y, pb.y), (pa.z + pb.z) * 0.5f};
                            found = true;
                        }
                    }
                if (!found) continue;
                RoadProp prop;
                prop.kind = RoadProp::Kind::Sign;
                prop.position = best;
                prop.rotY = rng.nextf() * 2.f * fuhgl::math::kPi;
                fuhgl::render::MeshData post =
                    fuhgl::render::shapes::boxData({0.045f, 0.85f, 0.045f}, {0.25f, 0.20f, 0.14f});
                shiftY(post, 0.85f);
                fuhgl::render::MeshData board =
                    fuhgl::render::shapes::boxData({0.42f, 0.16f, 0.03f}, {0.65f, 0.55f, 0.30f});
                shiftY(board, 1.78f);
                appendTransformed(prop.mesh, post, fuhgl::math::Mat4());
                appendTransformed(prop.mesh, board, fuhgl::math::Mat4());
                net.props.push_back(std::move(prop));
                ++signs;
            }
    }
}

} // namespace fuhglgraphics::procedural
