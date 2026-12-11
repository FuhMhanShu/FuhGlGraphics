#pragma once
// Internal helpers shared by the PA-1c/PA-3 "grown world" generators (caves,
// weathering, overgrowth, ruins, cave fauna, villages). Not installed.
#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>
#include <fuhglgraphics/math/deterministic.hpp>
#include <fuhglgraphics/math/noise.hpp>
#include <fuhglgraphics/procedural/dungeon_level.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace fuhglgraphics::procedural::grown {
using fuhgl::math::Vec3;
using fuhgl::render::MeshData;
namespace dm = fuhglgraphics::math::dmath;
constexpr float kPi = dm::kPi, kTwoPi = dm::kTwoPi;

inline bool fail(std::string* e, const char* m) { if (e) *e = m; return false; }
inline bool inRange(float v, float lo, float hi) { return std::isfinite(v) && v >= lo && v <= hi; }
inline float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }
inline float smooth01(float e0, float e1, float x) {
    const float t = clampf((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
inline float smin(float a, float b, float k) {
    const float h = clampf(.5f + .5f * (b - a) / k, 0.f, 1.f);
    return b + (a - b) * h - k * h * (1.f - h);
}
inline float smax(float a, float b, float k) { return -smin(-a, -b, k); }
inline Vec3 mix3(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }
inline Vec3 mul(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline Vec3 safeNormalize(Vec3 v, Vec3 fallback = {0, 1, 0}) {
    const float l = fuhgl::math::length(v);
    return l > 1e-12f ? v / l : fallback;
}
inline Vec3 clamp3(Vec3 c) { return {clampf(c.x, 0, 1), clampf(c.y, 0, 1), clampf(c.z, 0, 1)}; }

/// Deterministic splitmix64 stream.
struct Rng {
    std::uint64_t s;
    explicit Rng(std::uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ULL + 0x2545F4914F6CDD1DULL) {}
    float unit() {
        s += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = s;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z ^= z >> 31;
        return static_cast<float>(z >> 40) * (1.f / 16777216.f);
    }
    float range(float a, float b) { return a + (b - a) * unit(); }
    std::size_t index(std::size_t n) { return std::min(n - 1, static_cast<std::size_t>(unit() * static_cast<float>(n))); }
    Vec3 onSphere() {
        const float z = range(-1, 1), a = range(0, kTwoPi), r = std::sqrt(std::max(0.f, 1 - z * z));
        return {r * dm::cos(a), z, r * dm::sin(a)};
    }
};

/// Cheap integer hash -> [0,1).
inline float hash01(std::uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return static_cast<float>(x >> 8) * (1.f / 16777216.f);
}

struct MeshOut {
    MeshData* m;
    unsigned vertex(Vec3 pos, Vec3 n, Vec3 c, float u = 0, float v = 0) {
        const auto id = static_cast<unsigned>(m->vertexCount());
        m->vertices.insert(m->vertices.end(), {pos.x, pos.y, pos.z, n.x, n.y, n.z, c.x, c.y, c.z, u, v});
        return id;
    }
    void tri(unsigned a, unsigned b, unsigned c) { m->indices.insert(m->indices.end(), {a, b, c}); }
    void quad(unsigned a, unsigned b, unsigned c, unsigned d) { tri(a, b, c); tri(a, c, d); }
};

inline Vec3 vpos(const MeshData& m, std::size_t i) {
    const std::size_t o = i * MeshData::kFloatsPerVertex;
    return {m.vertices[o], m.vertices[o + 1], m.vertices[o + 2]};
}
inline Vec3 vnrm(const MeshData& m, std::size_t i) {
    const std::size_t o = i * MeshData::kFloatsPerVertex + 3;
    return {m.vertices[o], m.vertices[o + 1], m.vertices[o + 2]};
}
inline Vec3 vcol(const MeshData& m, std::size_t i) {
    const std::size_t o = i * MeshData::kFloatsPerVertex + 6;
    return {m.vertices[o], m.vertices[o + 1], m.vertices[o + 2]};
}
inline void setCol(MeshData& m, std::size_t i, Vec3 c) {
    const std::size_t o = i * MeshData::kFloatsPerVertex + 6;
    m.vertices[o] = c.x; m.vertices[o + 1] = c.y; m.vertices[o + 2] = c.z;
}
/// Appends `src` to `dst` (indices rebased).
inline void append(MeshData& dst, const MeshData& src) {
    const auto base = static_cast<unsigned>(dst.vertexCount());
    dst.vertices.insert(dst.vertices.end(), src.vertices.begin(), src.vertices.end());
    for (auto i : src.indices) dst.indices.push_back(base + i);
}

/// Unit icosphere (subdivided), shared vertices.
void icosphere(int subdiv, std::vector<Vec3>& verts, std::vector<unsigned>& tris);

/// Appends positions/triangles with area-weighted vertex normals and a color function.
template <class ColorFn>
void appendSmooth(MeshData& out, const std::vector<Vec3>& pos, const std::vector<unsigned>& tris, ColorFn&& color) {
    std::vector<Vec3> nrm(pos.size(), Vec3{});
    for (std::size_t i = 0; i < tris.size(); i += 3) {
        const Vec3 a = pos[tris[i]], b = pos[tris[i + 1]], c = pos[tris[i + 2]];
        const Vec3 n = fuhgl::math::cross(b - a, c - a);
        for (int k = 0; k < 3; ++k) nrm[tris[i + static_cast<std::size_t>(k)]] = nrm[tris[i + static_cast<std::size_t>(k)]] + n;
    }
    MeshOut o{&out};
    const auto base = static_cast<unsigned>(out.vertexCount());
    for (std::size_t i = 0; i < pos.size(); ++i) o.vertex(pos[i], safeNormalize(nrm[i]), color(pos[i], safeNormalize(nrm[i])));
    for (auto i : tris) out.indices.push_back(base + i);
}

/// Generalized cylinder along a polyline (parallel-transported frame), radius and
/// color per point; optional end caps. `sides` >= 3.
void appendTube(MeshData& out, const std::vector<Vec3>& path, const std::vector<float>& radius,
                const std::vector<Vec3>& color, int sides, bool capStart, bool capEnd);

/// Splits triangles (midpoint 4-split, up to `maxLevel` times per triangle) until
/// their longest edge is <= maxEdge. Attributes are interpolated linearly. New
/// vertices on shared edges lie exactly on the coarse edge (no gaps).
void refineMesh(MeshData& m, float maxEdge, int maxLevel = 5);

std::uint64_t fnv(std::uint64_t h, const void* data, std::size_t n);
inline std::uint64_t fnvF(std::uint64_t h, float f) { return fnv(h, &f, sizeof f); }
inline std::uint64_t fnvU(std::uint64_t h, std::uint32_t u) {
    for (int s = 0; s < 32; s += 8) { h ^= (u >> s) & 0xffu; h *= 1099511628211ull; }
    return h;
}
inline std::uint64_t fnvMesh(std::uint64_t h, const MeshData& m) {
    h = fnv(h, m.vertices.data(), m.vertices.size() * sizeof(float));
    return fnv(h, m.indices.data(), m.indices.size() * sizeof(unsigned));
}
constexpr std::uint64_t kFnvBasis = 1469598103934665603ull;

/// Uniform grid over triangles of one or more meshes, for closest-point queries
/// (surface-walking growth: ivy, roots).
class TriangleGrid {
public:
    void build(const std::vector<const MeshData*>& meshes, float cell);
    /// Closest surface point within `maxDist`; false if none.
    bool closest(Vec3 q, float maxDist, Vec3& point, Vec3& normal) const;
    /// First hit along a ray up to `maxT` (Moller-Trumbore).
    bool raycast(Vec3 o, Vec3 d, float maxT, float& t, Vec3& normal) const;
    bool empty() const { return tris_.empty(); }
    Vec3 lo() const { return lo_; }
    Vec3 hi() const { return hi_; }
    std::size_t triangleCount() const { return tris_.size(); }
    /// Triangle access (for sampling seed points).
    void triangle(std::size_t i, Vec3& a, Vec3& b, Vec3& c, Vec3& n) const;

private:
    struct Tri { Vec3 a, b, c, n; };
    std::vector<Tri> tris_;
    std::vector<std::vector<unsigned>> cells_;
    Vec3 lo_{}, hi_{};
    float cell_ = 1;
    int nx_ = 0, ny_ = 0, nz_ = 0;
    int cellIndex(int x, int y, int z) const { return (z * ny_ + y) * nx_ + x; }
};

/// Box (center, half extents) tilted about x, then z, then turned by `yaw`; flat
/// shaded faces with a slightly lighter top.
void box(MeshData& m, Vec3 center, Vec3 half, float yaw, float tiltX, float tiltZ, Vec3 color);
/// Grass tuft: thin bent blades, both windings.
void tuft(MeshData& m, Rng& rng, Vec3 base, float height, Vec3 tint);
/// Irregular flat patch (soil/moss) slightly above the floor.
void patch(MeshData& m, Rng& rng, const fuhglgraphics::math::Noise& noise, Vec3 c, float r, Vec3 color);
/// Placement of a period prop (era + kind value), with family and asset id.
DungeonPropPlacement placementOf(Era era, int kind, unsigned seed);
/// Rotation about +Y (the prop / placement yaw convention).
Vec3 rotYaw(Vec3 v, float yaw);
}  // namespace fuhglgraphics::procedural::grown
