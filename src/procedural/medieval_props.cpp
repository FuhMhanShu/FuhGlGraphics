// PA-2b standalone medieval props: furniture, doors, tools, containers and lighting.
// CPU only. Every builder runs once per LOD with the same parameters; random
// dimensions are drawn unconditionally at the top of a builder so all LODs share
// one silhouette, and per-part color variation is hashed from (seed, salt).
#include "fuhglgraphics/procedural/medieval_props.hpp"
#include <fuhglgraphics/math/deterministic.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

namespace fuhglgraphics::procedural {
namespace {
using fuhgl::math::Vec2;
using fuhgl::math::Vec3;
using fuhgl::math::lerp;
using fuhgl::render::MeshData;
namespace dm = fuhglgraphics::math::dmath;
using M = PropMaterial;
using K = MedievalPropKind;

constexpr float kPi = dm::kPi;
constexpr float kTwoPi = dm::kTwoPi;

bool fail(std::string* error, const char* message) {
    if (error) *error = message;
    return false;
}
bool inRange(float v, float lo, float hi) { return std::isfinite(v) && v >= lo && v <= hi; }
Vec3 mul(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }

std::uint32_t hash32(std::uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}
float unit(std::uint32_t h) { return static_cast<float>(h >> 8) * (1.f / 16777216.f); }

// ---------------------------------------------------------------- frames
/// Right-handed orthonormal frame: world = o + x*p.x + y*p.y + z*p.z.
struct Frame {
    Vec3 o{}, x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    Vec3 point(Vec3 p) const { return o + x * p.x + y * p.y + z * p.z; }
    Vec3 dir(Vec3 d) const { return x * d.x + y * d.y + z * d.z; }
};
Frame at(Vec3 o) { Frame f; f.o = o; return f; }
Frame rotX(Vec3 o, float a) {
    const float c = dm::cos(a), s = dm::sin(a);
    return {o, {1, 0, 0}, {0, c, s}, {0, -s, c}};
}
Frame rotY(Vec3 o, float a) {
    const float c = dm::cos(a), s = dm::sin(a);
    return {o, {c, 0, -s}, {0, 1, 0}, {s, 0, c}};
}
Frame rotZ(Vec3 o, float a) {
    const float c = dm::cos(a), s = dm::sin(a);
    return {o, {c, s, 0}, {-s, c, 0}, {0, 0, 1}};
}
/// Frame whose y axis points along `dir`; x follows `side` projected off y.
Frame along(Vec3 o, Vec3 dir, Vec3 side = {1, 0, 0}) {
    Frame f; f.o = o;
    f.y = fuhgl::math::normalize(dir);
    Vec3 x = side - f.y * fuhgl::math::dot(side, f.y);
    if (fuhgl::math::length(x) < 1e-4f) {
        const Vec3 alt = std::fabs(f.y.y) < .9f ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
        x = alt - f.y * fuhgl::math::dot(alt, f.y);
    }
    f.x = fuhgl::math::normalize(x);
    f.z = fuhgl::math::cross(f.x, f.y);
    return f;
}

using Poly = std::vector<Vec2>;
/// Sutherland-Hodgman clip of a convex CCW polygon to lo <= x <= hi.
Poly clipX(const Poly& in, float lo, float hi) {
    auto pass = [](const Poly& poly, float limit, bool keepAbove) {
        Poly out;
        for (std::size_t i = 0; i < poly.size(); ++i) {
            const Vec2 a = poly[i], b = poly[(i + 1) % poly.size()];
            const bool ia = keepAbove ? a.x >= limit : a.x <= limit;
            const bool ib = keepAbove ? b.x >= limit : b.x <= limit;
            if (ia) out.push_back(a);
            if (ia != ib) {
                const float t = (limit - a.x) / (b.x - a.x);
                out.push_back({limit, a.y + (b.y - a.y) * t});
            }
        }
        return out;
    };
    return pass(pass(in, lo, true), hi, false);
}

// ---------------------------------------------------------------- materials
struct MaterialInfo { const char* name; Vec3 color; float metallic, roughness; };
const MaterialInfo kMaterials[kPropMaterialCount] = {
    {"wood", {.40f, .28f, .18f}, 0.f, .78f},
    {"iron", {.24f, .24f, .25f}, .85f, .55f},
    {"bronze", {.58f, .40f, .19f}, .9f, .38f},
    {"stone", {.52f, .50f, .46f}, 0.f, .9f},
    {"cloth", {.64f, .58f, .47f}, 0.f, .95f},
    {"leather", {.36f, .22f, .12f}, 0.f, .7f},
    {"wax", {.90f, .86f, .72f}, 0.f, .45f},
    {"straw", {.78f, .66f, .36f}, 0.f, .95f},
    {"horn", {.82f, .66f, .40f}, 0.f, .5f},
    {"rope", {.60f, .50f, .33f}, 0.f, .95f},
    {"flame", {1.f, .62f, .22f}, 0.f, 1.f},
};
Vec3 woodColor(WoodTone tone) {
    switch (tone) {
    case WoodTone::Pine: return {.58f, .45f, .31f};
    case WoodTone::Walnut: return {.27f, .19f, .13f};
    default: return kMaterials[0].color;
    }
}
Vec3 baseColor(const MedievalPropParams& p, M m) {
    return m == M::Wood ? woodColor(p.wood) : kMaterials[static_cast<int>(m)].color;
}
Vec3 weathered(Vec3 c, M m, float w) {
    const float g = (c.x + c.y + c.z) / 3.f;
    switch (m) {
    case M::Iron: return lerp(c, {.36f, .20f, .11f}, .5f * w);
    case M::Bronze: return lerp(c, {.30f, .46f, .38f}, .35f * w);
    case M::Stone: return lerp(c, {.38f, .40f, .32f}, .25f * w) * (1.f - .1f * w);
    case M::Wax: return lerp(c, {.82f, .72f, .50f}, .4f * w);
    case M::Flame: return c;
    case M::Horn: return c * (1.f - .2f * w);
    default: return lerp(c, Vec3{g, g, g} * .9f, .45f * w) * (1.f - .35f * w);
    }
}
PropMaterialSlot slotFor(const MedievalPropParams& p, M m) {
    const auto& info = kMaterials[static_cast<int>(m)];
    PropMaterialSlot s;
    s.material = m; s.name = info.name;
    s.baseColor = weathered(baseColor(p, m), m, p.wear);
    s.metallic = info.metallic;
    s.roughness = std::min(1.f, info.roughness + (m == M::Iron ? .3f * p.wear : .05f * p.wear));
    if (m == M::Flame) s.emissive = {3.f, 1.6f, .5f};
    if (m == M::Horn && p.lit) s.emissive = {.35f, .2f, .07f};
    return s;
}

// ---------------------------------------------------------------- builder
struct PartBuild {
    std::string name;
    PropJoint joint = PropJoint::Fixed;
    Vec3 pivot{}, axis{0, 1, 0};
    float lo = 0, hi = 0;
    std::array<MeshData, kPropMaterialCount> meshes;
};

class Builder {
public:
    Builder(const MedievalPropParams& params, int detailLevel) : p(params), detail(detailLevel) {
        rng = 0x9E3779B97F4A7C15ULL ^ (static_cast<std::uint64_t>(p.seed) * 0xBF58476D1CE4E5B9ULL);
        grainPhase = kTwoPi * hashUnit(0, 99);
        part("body");
    }
    const MedievalPropParams& p;
    int detail;                       ///< 0 full, 1 reduced, 2 proxy
    Vec3 dye{1, 1, 1};                ///< multiplies the next parts' colors
    float bevel = 1.f;                ///< chamfer scale of LOD-0 boxes (0 = sharp, >1 = soft cloth)
    bool cylindrical = false;         ///< root auto collider is a cylinder
    std::vector<PartBuild> parts;
    std::vector<AssetSocket> sockets;
    std::vector<PropCollider> colliders;
    std::vector<PropLightHint> lights;
    int current = 0;

    bool fine() const { return detail == 0; }
    bool mid() const { return detail <= 1; }
    /// Round-part segments for this LOD, divided for small parts.
    int rs(int div = 1) const {
        const int base = detail == 0 ? p.radialSegments : detail == 1 ? std::max(6, p.radialSegments / 2)
                                                                       : std::max(6, p.radialSegments / 3);
        return std::max(detail == 2 ? 4 : 5, base / div);
    }
    /// Seeded uniform in [0,1). Draw only unconditionally (same sequence per LOD).
    float u() {
        rng += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = rng;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z ^= z >> 31;
        return static_cast<float>(z >> 40) * (1.f / 16777216.f);
    }
    /// base scaled by up to +-rel, modulated by params.variation.
    float v(float base, float rel) { return base * (1.f + rel * p.variation * (2.f * u() - 1.f)); }
    float hashUnit(unsigned salt, unsigned channel = 0) const {
        return unit(hash32(p.seed * 0x9E3779B1U ^ hash32(salt * 0x85EBCA6BU + channel)));
    }
    /// Signed jitter in [-1,1] scaled by variation (LOD-independent, hashed).
    float jit(unsigned salt, unsigned channel = 0) const { return (2.f * hashUnit(salt, channel) - 1.f) * p.variation; }

    void part(const char* name, PropJoint joint = PropJoint::Fixed, Vec3 pivot = {}, Vec3 axis = {0, 1, 0},
              float lo = 0, float hi = 0) {
        PartBuild b; b.name = name; b.joint = joint; b.pivot = pivot; b.axis = axis; b.lo = lo; b.hi = hi;
        parts.push_back(std::move(b));
        current = static_cast<int>(parts.size()) - 1;
    }
    void socket(const char* name, Vec3 pos, Vec3 forward = {0, 0, 1}) {
        if (detail == 0) sockets.push_back({name, pos, forward});
    }
    void collider(Vec3 center, Vec3 half, PropCollider::Shape shape = PropCollider::Shape::Box) {
        if (detail == 0) colliders.push_back({shape, parts[static_cast<std::size_t>(current)].name, center, half});
    }
    void light(Vec3 pos, float intensity, float radius) {
        if (detail == 0 && p.lit) {
            PropLightHint h; h.position = pos; h.intensity = intensity; h.radius = radius;
            lights.push_back(h);
        }
    }

    Vec3 color(M m, unsigned salt) const {
        static const float amp[kPropMaterialCount] = {.3f, .06f, .05f, .16f, .10f, .08f, .05f, .12f, .06f, .10f, 0.f};
        const float a = amp[static_cast<int>(m)];
        const Vec3 c = baseColor(p, m) * (1.f - .5f * a + a * hashUnit(salt, static_cast<unsigned>(m)));
        return mul(weathered(c, m, p.wear), m == M::Flame ? Vec3{1, 1, 1} : dye);
    }
    /// Baked per-vertex shading: material grain/mottling plus contact darkening near the floor.
    Vec3 shade(Vec3 c, M m, Vec3 q) const {
        if (m == M::Flame) return c;
        static const float amp[kPropMaterialCount] = {.10f, .07f, .05f, .08f, .05f, .07f, .02f, .09f, .03f, .06f, 0.f};
        static const float freq[kPropMaterialCount] = {31.f, 47.f, 41.f, 13.f, 23.f, 29.f, 11.f, 61.f, 17.f, 53.f, 1.f};
        const int i = static_cast<int>(m);
        const float f = freq[i], ph = grainPhase;
        float g = dm::sin(q.x * f + dm::sin(q.z * f * .37f + ph) * 1.7f + ph) * dm::sin(q.y * f * .73f + q.z * f * .91f + 1.3f);
        if (m == M::Wood) g = .6f * g + .4f * dm::sin((q.x + q.z) * 160.f + dm::sin(q.y * 9.f + ph) * 3.f);
        const float ao = .8f + .2f * std::min(1.f, std::max(0.f, q.y) / .2f);
        return c * ((1.f + amp[i] * g) * ao);
    }
    MeshData& mesh(M m) { return parts[static_cast<std::size_t>(current)].meshes[static_cast<std::size_t>(m)]; }
    unsigned emit(MeshData& mesh, M m, Vec3 pos, Vec3 n, Vec3 c, float uu, float vv) {
        const Vec3 col = shade(c, m, pos);
        const Vec3 q = pos - parts[static_cast<std::size_t>(current)].pivot;
        const auto id = static_cast<unsigned>(mesh.vertexCount());
        mesh.vertices.insert(mesh.vertices.end(), {q.x, q.y, q.z, n.x, n.y, n.z, col.x, col.y, col.z, uu, vv});
        return id;
    }
    /// Convex planar polygon (any vertex order) facing `n`, fan-triangulated.
    void face(M m, const std::vector<Vec3>& pts, Vec3 n, Vec3 col) {
        Vec3 c{};
        for (const auto& q : pts) c = c + q;
        c = c / static_cast<float>(pts.size());
        const Vec3 t = fuhgl::math::normalize(pts[0] - c), w = fuhgl::math::cross(n, t);
        std::vector<std::pair<float, Vec3>> sorted;
        for (const auto& q : pts) sorted.push_back({std::atan2(fuhgl::math::dot(q - c, w), fuhgl::math::dot(q - c, t)), q});
        std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        auto& out = mesh(m);
        const auto base = static_cast<unsigned>(out.vertexCount());
        for (const auto& s : sorted) emit(out, m, s.second, n, col, fuhgl::math::dot(s.second, t), fuhgl::math::dot(s.second, w));
        for (unsigned i = 1; i + 1 < sorted.size(); ++i) out.indices.insert(out.indices.end(), {base, base + i, base + i + 1});
    }

    // --- primitives (positions are prop space, rest pose) ---
    /// Box; at LOD 0 every edge is chamfered (6 faces, 12 bevels, 8 corner triangles).
    void obox(M m, const Frame& f, Vec3 h, unsigned salt = 0) {
        const float minHalf = std::min(h.x, std::min(h.y, h.z));
        const float c = std::min(.012f * bevel, minHalf * (bevel > 1.f ? .45f : .3f));
        const Vec3 col = color(m, salt);
        if (detail == 0 && bevel > 0 && minHalf >= .005f) {
            auto P = [&](int axis, Vec3 s) {
                Vec3 q{s.x * (h.x - c), s.y * (h.y - c), s.z * (h.z - c)};
                if (axis == 0) q.x = s.x * h.x; else if (axis == 1) q.y = s.y * h.y; else q.z = s.z * h.z;
                return f.point(q);
            };
            auto axisVec = [](int a, float s) { return a == 0 ? Vec3{s, 0, 0} : a == 1 ? Vec3{0, s, 0} : Vec3{0, 0, s}; };
            for (int a = 0; a < 3; ++a) for (float s : {-1.f, 1.f}) {
                std::vector<Vec3> pts;
                for (float s1 : {-1.f, 1.f}) for (float s2 : {-1.f, 1.f}) {
                    Vec3 sv = axisVec(a, s);
                    const int b1 = (a + 1) % 3, b2 = (a + 2) % 3;
                    sv = sv + axisVec(b1, s1) + axisVec(b2, s2);
                    pts.push_back(P(a, sv));
                }
                face(m, pts, f.dir(axisVec(a, s)), col);
            }
            for (int a = 0; a < 3; ++a) for (int b2 = a + 1; b2 < 3; ++b2) for (float sa : {-1.f, 1.f}) for (float sb : {-1.f, 1.f}) {
                const int k = 3 - a - b2;
                std::vector<Vec3> pts;
                for (float sk : {-1.f, 1.f}) {
                    const Vec3 sv = axisVec(a, sa) + axisVec(b2, sb) + axisVec(k, sk);
                    pts.push_back(P(a, sv));
                    pts.push_back(P(b2, sv));
                }
                face(m, pts, f.dir(fuhgl::math::normalize(axisVec(a, sa) + axisVec(b2, sb))), col);
            }
            for (float sx : {-1.f, 1.f}) for (float sy : {-1.f, 1.f}) for (float sz : {-1.f, 1.f}) {
                const Vec3 sv{sx, sy, sz};
                face(m, {P(0, sv), P(1, sv), P(2, sv)}, f.dir(fuhgl::math::normalize(sv)), col);
            }
            return;
        }
        const auto data = fuhgl::render::shapes::boxData(h, col);
        auto& out = mesh(m);
        const auto offset = static_cast<unsigned>(out.vertexCount());
        for (std::size_t i = 0; i < data.vertices.size(); i += MeshData::kFloatsPerVertex) {
            const float* v = &data.vertices[i];
            emit(out, m, f.point({v[0], v[1], v[2]}), f.dir({v[3], v[4], v[5]}), col, v[9], v[10]);
        }
        for (auto index : data.indices) out.indices.push_back(offset + index);
    }
    void box(M m, Vec3 center, Vec3 half, unsigned salt = 0) { obox(m, at(center), half, salt); }
    /// Rectangular beam from a to b; `side` orients the cross-section (hw along it).
    void beam(M m, Vec3 a, Vec3 b, float hw, float hd, unsigned salt = 0, Vec3 side = {1, 0, 0}) {
        obox(m, along((a + b) * .5f, b - a, side), {hw, fuhgl::math::length(b - a) * .5f, hd}, salt);
    }

    struct LatheOpts {
        float a0 = 0, a1 = kTwoPi;
        bool capStart = false, capEnd = false;
        float wobble = 0;            ///< relative radial noise (lumpy cloth, bark)
        float folds = 0;             ///< higher-frequency, height-varying folds (cloth, bark furrows)
        float scale = 1;             ///< radial scale (overlays such as patches)
    };
    /// Surface of revolution around frame y; path is (radius, height). Each path
    /// segment's outward normal is (dy, -dr), so paths may turn inward (rims,
    /// open bowls). Optional flat caps at the first/last path point.
    void lathe(M m, const Frame& f, const std::vector<Vec2>& path, int segs, unsigned salt, LatheOpts o) {
        auto& out = mesh(m);
        const Vec3 col = color(m, salt);
        const float ph1 = kTwoPi * hashUnit(salt, 11), ph2 = kTwoPi * hashUnit(salt, 12);
        const float ph3 = kTwoPi * hashUnit(salt, 13), ph4 = kTwoPi * hashUnit(salt, 14);
        auto wob = [&](float a, float y) {
            return o.scale * (1.f + o.wobble * (.6f * dm::sin(2.f * a + ph1) + .4f * dm::sin(3.f * a + ph2)) +
                              o.folds * (.6f * dm::sin(5.f * a + ph3 + y * 9.f) + .4f * dm::sin(7.f * a + ph4 - y * 13.f)));
        };
        auto ring = [&](float r, float y, float a) {
            const float w = wob(a, y);
            return f.point({r * w * dm::cos(a), y, r * w * dm::sin(a)});
        };
        for (std::size_t row = 1; row < path.size(); ++row) {
            const Vec2 s0 = path[row - 1], s1 = path[row];
            const float dr = s1.x - s0.x, dy = s1.y - s0.y, len = std::sqrt(dr * dr + dy * dy);
            if (len < 1e-6f) continue;
            const float nr = dy / len, ny = -dr / len;
            const auto base = static_cast<unsigned>(out.vertexCount());
            for (int i = 0; i <= segs; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(segs);
                const float a = o.a0 + (o.a1 - o.a0) * t, c = dm::cos(a), s = dm::sin(a);
                const Vec3 n = fuhgl::math::normalize(f.dir({nr * c, ny, nr * s}));
                emit(out, m, ring(s0.x, s0.y, a), n, col, t, 0);
                emit(out, m, ring(s1.x, s1.y, a), n, col, t, 1);
            }
            for (int i = 0; i < segs; ++i) {
                const auto q = base + 2u * static_cast<unsigned>(i);
                out.indices.insert(out.indices.end(), {q, q + 1, q + 2, q + 1, q + 3, q + 2});
            }
        }
        for (bool top : {false, true}) {
            if (!(top ? o.capEnd : o.capStart)) continue;
            const Vec2 s = top ? path.back() : path.front();
            const Vec3 n = f.dir({0, top ? 1.f : -1.f, 0});
            const auto center = emit(out, m, f.point({0, s.y, 0}), n, col, .5f, .5f);
            const auto base = static_cast<unsigned>(out.vertexCount());
            for (int i = 0; i < segs; ++i) {
                const float a = o.a0 + (o.a1 - o.a0) * static_cast<float>(i) / static_cast<float>(segs);
                emit(out, m, ring(s.x, s.y, a), n, col, .5f + .5f * dm::cos(a), .5f + .5f * dm::sin(a));
            }
            for (int i = 0; i < segs; ++i) {
                const auto a = base + static_cast<unsigned>(i), b = base + static_cast<unsigned>((i + 1) % segs);
                if (top) out.indices.insert(out.indices.end(), {center, b, a});
                else out.indices.insert(out.indices.end(), {center, a, b});
            }
        }
    }
    void lathe(M m, const Frame& f, const std::vector<Vec2>& path, int segs, unsigned salt = 0) {
        lathe(m, f, path, segs, salt, LatheOpts{});
    }
    /// Closed (optionally cone-shaped) cylinder from a to b.
    void cyl(M m, Vec3 a, Vec3 b, float ra, float rb, int segs, unsigned salt = 0) {
        LatheOpts o; o.capStart = o.capEnd = true;
        lathe(m, along(a, b - a), {{ra, 0}, {rb, fuhgl::math::length(b - a)}}, segs, salt, o);
    }
    /// Turned part from a to b: profile is (t in 0..1 along the axis, radius); closed.
    void turned(M m, Vec3 a, Vec3 b, const std::vector<Vec2>& profile, int segs, unsigned salt = 0) {
        const float len = fuhgl::math::length(b - a);
        std::vector<Vec2> path;
        for (const auto& q : profile) path.push_back({q.y, q.x * len});
        LatheOpts o; o.capStart = o.capEnd = true;
        lathe(m, along(a, b - a), path, segs, salt, o);
    }
    /// Domed nail / stud head on a surface with outward direction `dir`.
    void stud(M m, Vec3 pos, Vec3 dir, float r, unsigned salt = 0) {
        LatheOpts o; o.capStart = true;
        lathe(m, along(pos, dir), {{r, 0}, {r * .85f, r * .45f}, {r * .45f, r * .8f}, {0, r * .9f}}, 6, salt, o);
    }
    /// Swept round tube along a polyline (parallel-transport frames), per-point radii.
    void tube(M m, const std::vector<Vec3>& pts, const std::vector<float>& radii, int segs, unsigned salt = 0,
              bool caps = true) {
        const std::size_t n = pts.size();
        if (n < 2) return;
        auto& out = mesh(m);
        const Vec3 col = color(m, salt);
        auto tangent = [&](std::size_t i) {
            return fuhgl::math::normalize(pts[std::min(i + 1, n - 1)] - pts[i > 0 ? i - 1 : 0]);
        };
        auto radius = [&](std::size_t i) { return radii.size() == n ? radii[i] : radii.front(); };
        Vec3 t0 = tangent(0);
        const Vec3 ref = std::fabs(t0.y) < .9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
        Vec3 N = fuhgl::math::normalize(ref - t0 * fuhgl::math::dot(ref, t0));
        const auto start = static_cast<unsigned>(out.vertexCount());
        std::vector<Vec3> X(n), Z(n);
        for (std::size_t i = 0; i < n; ++i) {
            const Vec3 t = tangent(i);
            N = fuhgl::math::normalize(N - t * fuhgl::math::dot(N, t));
            X[i] = N; Z[i] = fuhgl::math::cross(N, t);
            for (int j = 0; j <= segs; ++j) {
                const float a = kTwoPi * static_cast<float>(j) / static_cast<float>(segs);
                const Vec3 d = X[i] * dm::cos(a) + Z[i] * dm::sin(a);
                emit(out, m, pts[i] + d * radius(i), d, col, static_cast<float>(j) / segs, static_cast<float>(i));
            }
        }
        const auto stride = static_cast<unsigned>(segs + 1);
        for (std::size_t i = 0; i + 1 < n; ++i) for (int j = 0; j < segs; ++j) {
            const auto a0 = start + static_cast<unsigned>(i) * stride + static_cast<unsigned>(j);
            const auto b0 = a0 + stride;
            out.indices.insert(out.indices.end(), {a0, b0, a0 + 1, b0, b0 + 1, a0 + 1});
        }
        if (!caps) return;
        for (bool top : {false, true}) {
            const std::size_t i = top ? n - 1 : 0;
            const Vec3 nn = tangent(i) * (top ? 1.f : -1.f);
            const auto center = emit(out, m, pts[i], nn, col, .5f, .5f);
            const auto base = static_cast<unsigned>(out.vertexCount());
            for (int j = 0; j < segs; ++j) {
                const float a = kTwoPi * static_cast<float>(j) / static_cast<float>(segs);
                emit(out, m, pts[i] + (X[i] * dm::cos(a) + Z[i] * dm::sin(a)) * radius(i), nn, col, 0, 0);
            }
            for (int j = 0; j < segs; ++j) {
                const auto a = base + static_cast<unsigned>(j), b = base + static_cast<unsigned>((j + 1) % segs);
                if (top) out.indices.insert(out.indices.end(), {center, b, a});
                else out.indices.insert(out.indices.end(), {center, a, b});
            }
        }
    }
    /// Ring in the frame's xz plane (major radius R, tube radius r), optional arc.
    void torus(M m, const Frame& f, float R, float r, int segMajor, int segMinor, unsigned salt = 0,
               float a0 = 0, float a1 = kTwoPi) {
        auto& out = mesh(m);
        const Vec3 col = color(m, salt);
        const auto base = static_cast<unsigned>(out.vertexCount());
        for (int i = 0; i <= segMajor; ++i) {
            const float a = a0 + (a1 - a0) * static_cast<float>(i) / static_cast<float>(segMajor);
            for (int j = 0; j <= segMinor; ++j) {
                const float b = kTwoPi * static_cast<float>(j) / static_cast<float>(segMinor);
                const Vec3 n{dm::cos(a) * dm::cos(b), dm::sin(b), dm::sin(a) * dm::cos(b)};
                const Vec3 c{R * dm::cos(a), 0, R * dm::sin(a)};
                emit(out, m, f.point(c + n * r), f.dir(n), col, static_cast<float>(i) / segMajor,
                     static_cast<float>(j) / segMinor);
            }
        }
        const auto stride = static_cast<unsigned>(segMinor + 1);
        for (int i = 0; i < segMajor; ++i) for (int j = 0; j < segMinor; ++j) {
            const auto v00 = base + static_cast<unsigned>(i) * stride + static_cast<unsigned>(j);
            const auto v10 = v00 + stride, v01 = v00 + 1, v11 = v10 + 1;
            out.indices.insert(out.indices.end(), {v00, v01, v10, v10, v01, v11});
        }
    }
    /// Convex CCW polygon (frame xy) extruded +-hd along frame z.
    void prism(M m, const Frame& f, const Poly& poly, float hd, unsigned salt = 0) {
        if (poly.size() < 3) return;
        auto& out = mesh(m);
        const Vec3 col = color(m, salt);
        for (bool front : {true, false}) {
            const float z = front ? hd : -hd;
            const Vec3 n = f.dir({0, 0, front ? 1.f : -1.f});
            const auto base = static_cast<unsigned>(out.vertexCount());
            for (const Vec2 q : poly) emit(out, m, f.point({q.x, q.y, z}), n, col, q.x, q.y);
            for (unsigned i = 1; i + 1 < poly.size(); ++i) {
                if (front) out.indices.insert(out.indices.end(), {base, base + i, base + i + 1});
                else out.indices.insert(out.indices.end(), {base, base + i + 1, base + i});
            }
        }
        for (std::size_t i = 0; i < poly.size(); ++i) {
            const Vec2 a = poly[i], b = poly[(i + 1) % poly.size()];
            const float dx = b.x - a.x, dy = b.y - a.y, len = std::sqrt(dx * dx + dy * dy);
            if (len < 1e-6f) continue;
            const Vec3 n = f.dir({dy / len, -dx / len, 0});
            const auto A = emit(out, m, f.point({a.x, a.y, -hd}), n, col, 0, 0);
            const auto B = emit(out, m, f.point({b.x, b.y, -hd}), n, col, len, 0);
            const auto C = emit(out, m, f.point({b.x, b.y, hd}), n, col, len, 2 * hd);
            const auto D = emit(out, m, f.point({a.x, a.y, hd}), n, col, 0, 2 * hd);
            out.indices.insert(out.indices.end(), {A, B, C, A, C, D});
        }
    }
    /// Teardrop flame along `dir` from `base` (only when params.lit): outer flame + bright core.
    void flame(Vec3 base, float size, Vec3 dir = {0, 1, 0}) {
        if (!p.lit) return;
        LatheOpts o; o.capStart = o.capEnd = true;
        lathe(M::Flame, along(base, dir), {{size * .3f, 0}, {size * .48f, size * .22f}, {size * .4f, size * .5f},
              {size * .2f, size * .78f}, {size * .02f, size}}, std::max(5, rs(2)), 0, o);
        if (fine()) {
            dye = {1.f, 1.f, .7f};
            lathe(M::Flame, along(base - dir * (size * .02f), dir), {{size * .16f, 0}, {size * .22f, size * .18f},
                  {size * .1f, size * .45f}, {size * .01f, size * .55f}}, 5, 1, o);
            dye = {1, 1, 1};
        }
    }
    /// Blocks of dressed stone (ashlar) filling a z-facing wall box; LOD >= 1: one box.
    void ashlar(Vec3 c, Vec3 h, float courseH, float blockL, unsigned salt) {
        if (!fine()) { box(M::Stone, c, h, salt); return; }
        const int rows = std::max(1, static_cast<int>(2.f * h.y / courseH + .5f));
        const float ch = 2.f * h.y / rows, g = .005f;
        for (int r = 0; r < rows; ++r) {
            float x = -h.x;
            unsigned k = 0;
            while (x < h.x - 1e-3f) {
                const unsigned s = salt + static_cast<unsigned>(r) * 64u + k;
                float len = blockL * (1.f + .2f * jit(s, 1)) * ((r % 2 && k == 0) ? .5f : 1.f);
                if (x + len > h.x - blockL * .3f) len = h.x - x;
                const float bulge = .006f * hashUnit(s, 2);
                box(M::Stone, c + Vec3{x + len * .5f, -h.y + ch * (r + .5f), 0}, {len * .5f - g, ch * .5f - g, h.z + bulge}, s);
                x += len; ++k;
            }
        }
    }
    /// Flat spiral points (decorative iron curls) in the plane (u, v) around c.
    static std::vector<Vec3> spiral(Vec3 c, Vec3 u, Vec3 v, float r0, float r1, float a0, float a1, int n) {
        std::vector<Vec3> pts;
        for (int i = 0; i <= n; ++i) {
            const float t = static_cast<float>(i) / n, a = a0 + (a1 - a0) * t, r = r0 + (r1 - r0) * t;
            pts.push_back(c + u * (r * dm::cos(a)) + v * (r * dm::sin(a)));
        }
        return pts;
    }

private:
    std::uint64_t rng;
    float grainPhase = 0;
};

/// Raises a tilted round leg's foot so its bottom cap just touches y = 0.
Vec3 grounded(Vec3 foot, Vec3 top, float r) {
    const Vec3 d = top - foot;
    const float len = fuhgl::math::length(d);
    return foot + Vec3{0, r * std::sqrt(d.x * d.x + d.z * d.z) / len, 0};
}
/// Turned-leg profile (t, radius scale) with beads and a taper; plain at LOD >= 1.
std::vector<Vec2> legProfile(const Builder& b, float r) {
    if (!b.fine()) return {{0, r * .85f}, {1, r}};
    return {{0, r * .8f}, {.05f, r * .9f}, {.3f, r * .75f}, {.36f, r * 1.15f}, {.4f, r * .8f}, {.62f, r * .95f},
            {.66f, r * 1.2f}, {.7f, r * .9f}, {.93f, r}, {1, r * 1.05f}};
}
/// Iron strap with a curled (spiral) end lying on a z-facing surface.
void strapCurl(Builder& b, Vec3 end, float dirX, float zFace, float r) {
    if (!b.fine()) return;
    auto pts = Builder::spiral(end + Vec3{dirX * .035f, 0, 0}, {-dirX, 0, 0}, {0, 1, 0}, .035f, .008f, 0.f, kTwoPi * .9f, 14);
    for (auto& q : pts) q.z = zFace;
    b.tube(M::Iron, pts, {r}, 5, 90);
    auto down = Builder::spiral(end + Vec3{dirX * .035f, 0, 0}, {-dirX, 0, 0}, {0, -1, 0}, .035f, .008f, 0.f, kTwoPi * .9f, 14);
    for (auto& q : down) q.z = zFace;
    b.tube(M::Iron, down, {r}, 5, 91);
}

// ---------------------------------------------------------------- furniture
void trestleTable(Builder& b) {
    const float L = b.v(1.8f, .15f), D = b.v(.8f, .12f), H = b.v(.76f, .05f), t = .05f;
    const int planks = b.detail == 2 ? 1 : 3;
    const float cleat = b.mid() ? .06f : 0.f, pw = D / planks, gap = b.fine() ? .004f : 0.f;
    for (int i = 0; i < planks; ++i) {
        const float dy = b.fine() ? .0015f * b.jit(1 + i) : 0.f;
        b.box(M::Wood, {0, H - t * .5f + dy, -D * .5f + pw * (i + .5f)}, {L * .5f - cleat, t * .5f, pw * .5f - gap}, 1 + i);
    }
    if (b.mid()) for (float s : {-1.f, 1.f}) {
        b.box(M::Wood, {s * (L * .5f - cleat * .5f), H - t * .5f, 0}, {cleat * .5f, t * .5f, D * .5f}, 5);
        if (b.fine()) for (int k = 0; k < 3; ++k)
            b.cyl(M::Wood, {s * (L * .5f - cleat * .5f), H - .004f, (k - 1) * D * .32f},
                  {s * (L * .5f - cleat * .5f), H + .002f, (k - 1) * D * .32f}, .011f, .011f, 6, 6);
    }
    const float tx = L * .5f - .28f;
    Frame side; side.x = {0, 0, 1}; side.y = {0, 1, 0}; side.z = {-1, 0, 0};
    for (float x : {-tx, tx}) {
        side.o = {x, 0, 0};
        // Tapered foot and bearer (side profile), angled legs, a carved lower brace.
        b.prism(M::Wood, side, {{-D * .44f, 0}, {D * .44f, 0}, {D * .40f, .05f}, {D * .3f, .075f}, {-D * .3f, .075f}, {-D * .40f, .05f}}, .045f, 11);
        b.prism(M::Wood, side, {{-D * .32f, H - t - .06f}, {D * .32f, H - t - .06f}, {D * .44f, H - t}, {-D * .44f, H - t}}, .04f, 10);
        for (float s : {-1.f, 1.f})
            b.beam(M::Wood, {x, .07f, s * D * .3f}, {x, H - t - .05f, s * D * .12f}, .035f, .03f, 12);
        if (b.fine()) b.box(M::Wood, {x, .42f, 0}, {.02f, .025f, D * .2f}, 15);
    }
    b.box(M::Wood, {0, .26f, 0}, {tx + .08f, .035f, .025f}, 13);
    if (b.fine()) for (float x : {-tx - .1f, tx + .1f}) b.box(M::Wood, {x, .26f, 0}, {.012f, .055f, .014f}, 14);
    b.socket("surface", {0, H, 0}, {0, 1, 0});
}

void bench(Builder& b) {
    const float L = b.v(1.5f, .15f), D = b.v(.30f, .1f), H = b.v(.46f, .06f), t = .055f;
    if (b.fine()) {
        // Seat with rounded ends (half-disc prisms) and a lighter worn sitting area.
        b.box(M::Wood, {0, H - t * .5f, 0}, {L * .5f - D * .5f, t * .5f, D * .5f}, 1);
        Frame top; top.o = {0, H - t * .5f, 0}; top.x = {1, 0, 0}; top.y = {0, 0, -1}; top.z = {0, 1, 0};
        for (float s : {-1.f, 1.f}) {
            Poly half;
            for (int i = 0; i <= 8; ++i) {
                const float a = -kPi * .5f + kPi * i / 8.f;
                half.push_back({s * (L * .5f - D * .5f + D * .5f * dm::cos(a)), s * D * .5f * dm::sin(a)});
            }
            b.prism(M::Wood, top, half, t * .5f - .001f, 1);
        }
        b.dye = {1.12f, 1.1f, 1.06f};
        b.box(M::Wood, {0, H + .0005f, 0}, {L * .3f, .001f, D * .3f}, 1);
        b.dye = {1, 1, 1};
        for (float sz : {-1.f, 1.f}) b.box(M::Wood, {0, H - t - .03f, sz * D * .38f}, {L * .5f - .22f, .03f, .012f}, 7);
    } else {
        b.box(M::Wood, {0, H - t * .5f, 0}, {L * .5f, t * .5f, D * .5f}, 1);
    }
    for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f}) {
        const Vec3 top{sx * (L * .5f - .16f), H - t, sz * D * .22f};
        b.turned(M::Wood, grounded({sx * (L * .5f - .06f), 0, sz * D * .45f}, top, .026f), top, legProfile(b, .029f), b.rs(2), 2);
        if (b.fine()) b.cyl(M::Wood, top, top + Vec3{0, t + .003f, 0}, .021f, .021f, b.rs(2), 3);
    }
    if (b.mid()) {
        const float rx = L * .5f - .115f;
        for (float sx : {-1.f, 1.f}) b.box(M::Wood, {sx * rx, .2f, 0}, {.02f, .02f, D * .36f}, 4);
        b.box(M::Wood, {0, .2f, 0}, {rx, .02f, .02f}, 5);
    }
    b.socket("seat_left", {-L * .25f, H, 0}, {0, 1, 0});
    b.socket("seat_right", {L * .25f, H, 0}, {0, 1, 0});
}

void stool(Builder& b) {
    const float R = b.v(.17f, .12f), H = b.v(.45f, .08f), t = .04f;
    Builder::LatheOpts caps; caps.capStart = caps.capEnd = true;
    const std::vector<Vec2> seat = b.fine()
        ? std::vector<Vec2>{{R * .9f, 0}, {R * .97f, t * .15f}, {R, t * .4f}, {R * .99f, t * .7f}, {R * .95f, t * .92f}, {R * .85f, t}}
        : std::vector<Vec2>{{R * .94f, 0}, {R, t * .45f}, {R * .97f, t}};
    b.lathe(M::Wood, at({0, H - t, 0}), seat, b.rs(), 1, caps);
    if (b.fine()) {
        // Slightly dished, worn seat centre and three wedged leg tops.
        b.dye = {1.1f, 1.08f, 1.04f};
        b.lathe(M::Wood, at({0, H, 0}), {{R * .6f, 0}, {R * .3f, .001f}}, b.rs(), 1, caps);
        b.dye = {1, 1, 1};
    }
    Vec3 foot[3], top[3];
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        top[k] = d * (R * .55f) + Vec3{0, H - t, 0};
        foot[k] = grounded(d * (R * 1.08f), top[k], .022f);
        b.turned(M::Wood, foot[k], top[k], legProfile(b, .025f), b.rs(2), 2 + k);
        if (b.fine()) b.cyl(M::Wood, top[k], top[k] + Vec3{0, t + .002f, 0}, .018f, .018f, 6, 5);
    }
    if (b.mid()) {
        const float f = .17f / (H - t);
        for (int k = 0; k < 3; ++k)
            b.turned(M::Wood, lerp(foot[k], top[k], f), lerp(foot[(k + 1) % 3], top[(k + 1) % 3], f),
                     b.fine() ? std::vector<Vec2>{{0, .011f}, {.45f, .014f}, {.5f, .016f}, {.55f, .014f}, {1, .011f}}
                              : std::vector<Vec2>{{0, .012f}, {1, .012f}}, b.rs(3), 6);
    }
    b.cylindrical = true;
    b.socket("seat", {0, H, 0}, {0, 1, 0});
}

void chair(Builder& b) {
    const float W = b.v(.46f, .08f), D = b.v(.42f, .08f), H = b.v(.45f, .05f), BH = b.v(1.f, .08f), t = .04f;
    // Seat frame rails with a woven rush seat (LOD 0) or a plank.
    if (b.fine()) {
        for (float s : {-1.f, 1.f}) {
            b.box(M::Wood, {0, H - .03f, s * (D * .5f - .03f)}, {W * .5f - .03f, .022f, .018f}, 1);
            b.box(M::Wood, {s * (W * .5f - .03f), H - .03f, 0}, {.018f, .022f, D * .5f - .03f}, 1);
        }
        const int n = 9;
        b.dye = {.78f, .72f, .58f}; // dried rush
        for (int i = 0; i < n; ++i) {
            const float fx = -W * .5f + .05f + (W - .1f) * (i + .5f) / n, fz = -D * .5f + .05f + (D - .1f) * (i + .5f) / n;
            b.box(M::Straw, {fx, H - .012f + (i % 2) * .003f, 0}, {(W - .1f) * .5f / n - .002f, .004f, D * .5f - .045f}, 20 + i);
            b.box(M::Straw, {0, H - .009f - (i % 2) * .003f, fz}, {W * .5f - .045f, .004f, (D - .1f) * .5f / n - .002f}, 40 + i);
        }
        b.dye = {1, 1, 1};
    } else {
        b.box(M::Wood, {0, H - t * .5f, 0}, {W * .5f, t * .5f, D * .5f}, 1);
    }
    for (float s : {-1.f, 1.f}) {
        if (b.fine()) b.turned(M::Wood, {s * (W * .5f - .03f), 0, D * .5f - .03f}, {s * (W * .5f - .03f), H - .01f, D * .5f - .03f}, legProfile(b, .026f), b.rs(2), 2);
        else b.box(M::Wood, {s * (W * .5f - .03f), (H - t) * .5f, D * .5f - .03f}, {.025f, (H - t) * .5f, .025f}, 2);
        b.box(M::Wood, {s * (W * .5f - .03f), BH * .5f, -D * .5f + .03f}, {.028f, BH * .5f, .028f}, 3);
        if (b.fine()) {
            Builder::LatheOpts caps; caps.capEnd = true;
            b.lathe(M::Wood, at({s * (W * .5f - .03f), BH, -D * .5f + .03f}),
                    {{.02f, 0}, {.034f, .015f}, {.024f, .03f}, {.03f, .045f}, {.006f, .07f}}, b.rs(2), 4, caps);
        }
    }
    if (b.fine()) {
        // Arched top rail, lower rail and turned spindles.
        Frame back; back.o = {0, BH - .1f, -D * .5f + .03f};
        const float half = W * .5f - .03f, rise = .06f;
        Poly arch{{-half, 0}, {half, 0}};
        for (int i = 1; i < 10; ++i) {
            const float x = half - 2.f * half * i / 10.f;
            arch.push_back({x, .05f + rise * (1.f - (x / half) * (x / half))});
        }
        b.prism(M::Wood, back, arch, .014f, 5);
        b.box(M::Wood, {0, H + .16f, -D * .5f + .03f}, {half, .025f, .014f}, 6);
        for (int i = 0; i < 4; ++i) {
            const float x = -half + 2.f * half * (i + 1) / 5.f;
            b.turned(M::Wood, {x, H + .185f, -D * .5f + .03f}, {x, BH - .1f, -D * .5f + .03f},
                     {{0, .009f}, {.15f, .013f}, {.5f, .016f}, {.85f, .013f}, {1, .009f}}, b.rs(3), 7);
        }
    } else if (b.mid()) {
        for (float y : {H + .2f, H + .36f, BH - .06f})
            b.box(M::Wood, {0, y, -D * .5f + .03f}, {W * .5f - .03f, .035f, .012f}, 5 + static_cast<unsigned>(y * 10));
    } else {
        b.box(M::Wood, {0, (H + BH) * .5f, -D * .5f + .03f}, {W * .5f - .03f, (BH - H) * .5f - .03f, .012f}, 5);
    }
    if (b.mid()) {
        b.box(M::Wood, {0, .15f, D * .5f - .03f}, {W * .5f - .03f, .015f, .015f}, 9);
        for (float s : {-1.f, 1.f}) b.box(M::Wood, {s * (W * .5f - .03f), .12f, 0}, {.015f, .015f, D * .5f - .03f}, 9);
    }
    b.socket("seat", {0, H, .02f}, {0, 0, 1});
}

void bed(Builder& b) {
    const float L = b.v(2.f, .08f), W = b.v(1.f, .12f), HH = b.v(.95f, .1f), HF = b.v(.6f, .1f);
    for (float sz : {-1.f, 1.f}) {
        if (b.fine()) {
            b.turned(M::Wood, {-L * .5f, 0, sz * W * .5f}, {-L * .5f, HH, sz * W * .5f},
                     {{0, .05f}, {.4f, .045f}, {.45f, .055f}, {.5f, .042f}, {.9f, .045f}, {.95f, .055f}, {1, .045f}}, b.rs(2), 1);
            b.turned(M::Wood, {L * .5f, 0, sz * W * .5f}, {L * .5f, HF, sz * W * .5f},
                     {{0, .05f}, {.55f, .045f}, {.6f, .055f}, {.65f, .042f}, {1, .045f}}, b.rs(2), 2);
        } else {
            b.box(M::Wood, {-L * .5f, HH * .5f, sz * W * .5f}, {.05f, HH * .5f, .05f}, 1);
            b.box(M::Wood, {L * .5f, HF * .5f, sz * W * .5f}, {.05f, HF * .5f, .05f}, 2);
        }
        b.box(M::Wood, {0, .32f, sz * W * .5f}, {L * .5f - .05f, .07f, .025f}, 3);
        if (b.fine()) for (float x : {-L * .5f, L * .5f}) {
            Builder::LatheOpts caps; caps.capEnd = true;
            b.lathe(M::Wood, at({x, x < 0 ? HH : HF, sz * W * .5f}),
                    {{.03f, 0}, {.055f, .025f}, {.05f, .045f}, {.025f, .06f}, {.03f, .075f}, {.004f, .11f}}, b.rs(2), 4, caps);
        }
    }
    for (float x : {-L * .5f, L * .5f}) b.box(M::Wood, {x, .32f, 0}, {.025f, .07f, W * .5f - .05f}, 5);
    const int boards = b.mid() ? 3 : 1;
    const float hb = (HH - .55f) / boards;
    for (int i = 0; i < boards; ++i)
        b.box(M::Wood, {-L * .5f, .45f + hb * (i + .5f), 0}, {.02f, hb * .5f - (b.fine() ? .004f : 0.f), W * .5f - .05f}, 6 + i);
    if (b.fine()) {
        // Arched cresting with a carved roundel on the headboard.
        Frame crest; crest.o = {-L * .5f, HH - .1f, 0}; crest.x = {0, 0, 1}; crest.y = {0, 1, 0}; crest.z = {-1, 0, 0};
        const float half = W * .5f - .05f;
        Poly arch{{-half, 0}, {half, 0}};
        for (int i = 1; i < 12; ++i) {
            const float x = half - 2.f * half * i / 12.f;
            arch.push_back({x, .03f + .09f * (1.f - (x / half) * (x / half))});
        }
        b.prism(M::Wood, crest, arch, .02f, 6);
        b.torus(M::Wood, rotZ({-L * .5f + .024f, HH - .2f, 0}, kPi * .5f), .07f, .012f, 16, 5, 7);
        b.stud(M::Wood, {-L * .5f + .024f, HH - .2f, 0}, {1, 0, 0}, .03f, 8);
    }
    b.box(M::Wood, {L * .5f, (.4f + HF - .04f) * .5f, 0}, {.02f, (HF - .44f) * .5f, W * .5f - .05f}, 9);
    // Straw-stuffed mattress, linen sheet, pillow and a striped wool blanket.
    b.bevel = 3.f;
    b.box(M::Cloth, {0, .43f, 0}, {L * .5f - .04f, .08f, W * .5f - .04f}, 10);
    b.box(M::Cloth, {-L * .5f + .26f, .55f, 0}, {.15f, .045f, W * .31f}, 11);
    b.bevel = 1.f;
    b.dye = {.62f, .30f, .22f}; // madder-dyed wool blanket
    b.box(M::Cloth, {.18f, .52f, 0}, {L * .5f - .26f, .012f, W * .5f - .02f}, 12);
    if (b.mid()) for (float sz : {-1.f, 1.f})
        b.box(M::Cloth, {.18f, .45f, sz * (W * .5f - .02f)}, {L * .5f - .26f, .075f, .01f}, 13);
    if (b.fine()) {
        b.dye = {.85f, .7f, .35f};
        for (float x : {-.05f, .02f, .62f, .69f}) {
            b.box(M::Cloth, {x, .5325f, 0}, {.018f, .0015f, W * .5f - .02f}, 14);
            for (float sz : {-1.f, 1.f}) b.box(M::Cloth, {x, .45f, sz * (W * .5f - .008f)}, {.018f, .075f, .0015f}, 14);
        }
        b.dye = {.95f, .93f, .86f};
        b.bevel = 2.f;
        b.box(M::Cloth, {-.36f, .535f, 0}, {.07f, .016f, W * .5f - .015f}, 15); // folded-back sheet
        b.bevel = 1.f;
    }
    b.dye = {1, 1, 1};
    b.socket("sleep", {0, .53f, 0}, {0, 1, 0});
    b.socket("head", {-L * .5f + .26f, .6f, 0}, {1, 0, 0});
}

void shelf(Builder& b) {
    const float W = b.v(.9f, .1f), H = b.v(1.6f, .1f), D = b.v(.34f, .1f), t = .025f;
    const int n = 4;
    Frame side; side.x = {0, 0, 1}; side.y = {0, 1, 0}; side.z = {-1, 0, 0};
    for (float s : {-1.f, 1.f}) {
        side.o = {s * (W * .5f - t * .5f), 0, 0};
        if (b.fine()) {
            // Shaped side: cut-out feet, sloped front top and a scrolled crest.
            b.prism(M::Wood, side, {{-D * .5f, .06f}, {D * .5f, .06f}, {D * .5f, H - .2f}, {D * .5f - .07f, H}, {-D * .5f, H}}, t * .5f, 1);
            for (float z : {-D * .5f + .04f, D * .5f - .04f})
                b.prism(M::Wood, side, {{z - .04f, 0}, {z + .04f, 0}, {z + .04f, .061f}, {z - .04f, .061f}}, t * .5f, 1);
            b.tube(M::Iron, Builder::spiral({s * (W * .5f + .002f), H - .35f, D * .5f - .02f}, {0, 0, -1}, {0, 1, 0}, .05f, .01f, 0, kTwoPi * .85f, 16), {.004f}, 5, 2);
            for (int k = 0; k < 3; ++k) b.stud(M::Wood, {s * (W * .5f), .35f + k * .4f, 0}, {s, 0, 0}, .009f, 3);
        } else {
            b.box(M::Wood, {s * (W * .5f - t * .5f), H * .5f, 0}, {t * .5f, H * .5f, D * .5f}, 1);
        }
    }
    for (int i = 0; i < n; ++i) {
        const float y = .08f + i * (H - .08f - t * .5f) / (n - 1);
        b.box(M::Wood, {0, y, 0}, {W * .5f - t, t * .5f, D * .5f - .01f}, 2 + i);
        if (b.fine() && i > 0 && i + 1 < n) b.box(M::Wood, {0, y + .018f, D * .5f - .018f}, {W * .5f - t, .008f, .006f}, 6);
        char name[16];
        std::snprintf(name, sizeof name, "shelf_%d", i);
        b.socket(name, {0, y + t * .5f, 0}, {0, 1, 0});
    }
    if (b.mid()) {
        b.box(M::Wood, {0, .035f, D * .5f - .012f}, {W * .5f - t, .035f, .01f}, 7);
        b.box(M::Wood, {0, H + .012f, .01f}, {W * .5f + .02f, .012f, D * .5f + .02f}, 10);
        b.beam(M::Wood, {-W * .5f + t, .1f, -D * .5f + .008f}, {W * .5f - t, H - .1f, -D * .5f + .008f}, .007f, .03f, 8, {0, 0, 1});
        if (b.fine())
            b.beam(M::Wood, {W * .5f - t, .1f, -D * .5f + .022f}, {-W * .5f + t, H - .1f, -D * .5f + .022f}, .007f, .03f, 9, {0, 0, 1});
    }
}

// ---------------------------------------------------------------- doors
/// Ring pull on a door face (front: +z), ring plane parallel to the face, with a round rosette.
void ringPull(Builder& b, Vec3 c, float face) {
    if (b.fine()) {
        b.cyl(M::Iron, c - Vec3{0, 0, face * .004f}, c + Vec3{0, 0, face * .006f}, .045f, .04f, 10, 40);
        b.stud(M::Iron, c + Vec3{0, 0, face * .006f}, {0, 0, face}, .014f, 40);
    } else {
        b.box(M::Iron, c, {.03f, .04f, .004f}, 40);
    }
    b.torus(M::Iron, rotX(c + Vec3{0, -.05f, face * .012f}, kPi * .5f), .045f, .006f, b.rs(), 5, 41);
}

void plankDoor(Builder& b) {
    const float W = b.v(.95f, .06f), H = b.v(2.f, .05f), lt = .045f, fw = .1f, fd = .22f;
    b.parts[0].name = "frame";
    for (float s : {-1.f, 1.f}) {
        b.box(M::Wood, {s * (W * .5f + fw * .5f), H * .5f, 0}, {fw * .5f, H * .5f, fd * .5f}, 1);
        b.collider({s * (W * .5f + fw * .5f), H * .5f, 0}, {fw * .5f, H * .5f, fd * .5f});
        if (b.fine()) {
            for (float y : {.4f, H * .5f, H - .3f}) b.box(M::Iron, {s * (W * .5f + .004f), y, -lt}, {.004f, .03f, .012f}, 4);
            b.box(M::Stone, {s * (W * .5f + fw * .5f), .06f, 0}, {fw * .5f + .02f, .06f, fd * .5f + .02f}, 5);
        }
    }
    b.box(M::Wood, {0, H + fw * .5f, 0}, {W * .5f + fw, fw * .5f, fd * .5f}, 2);
    b.collider({0, H + fw * .5f, 0}, {W * .5f + fw, fw * .5f, fd * .5f});
    if (b.fine()) b.box(M::Wood, {0, H + fw + .015f, .01f}, {W * .5f + fw + .04f, .015f, fd * .5f + .03f}, 6);
    b.box(M::Stone, {0, .012f, 0}, {W * .5f, .012f, fd * .5f}, 3);

    b.part("leaf", PropJoint::Hinge, {-W * .5f + .005f, 0, 0}, {0, 1, 0}, 0.f, 1.75f);
    const int planks = b.mid() ? 5 : 1;
    const float w = W - .01f, pw = w / planks, gap = b.fine() ? .003f : 0.f;
    for (int i = 0; i < planks; ++i) {
        const float dz = b.fine() ? .003f * b.jit(10 + i) : 0.f;
        b.box(M::Wood, {-w * .5f + pw * (i + .5f), (H + .01f) * .5f, dz}, {pw * .5f - gap, (H - .03f) * .5f, lt * .5f}, 10 + i);
    }
    b.collider({0, (H + .01f) * .5f, 0}, {w * .5f, (H - .03f) * .5f, lt * .5f + .02f});
    const float bz = -lt * .5f - .0125f, fz = lt * .5f + .004f;
    if (b.mid()) {
        for (float y : {.35f, H - .4f}) {
            b.box(M::Wood, {0, y, bz}, {w * .5f - .05f, .06f, .0125f}, 20);
            const float len = .32f * W;
            b.box(M::Iron, {-w * .5f + len, y, fz}, {len, .022f, .004f}, 21);
            if (b.fine()) {
                // Strap hinge: knuckle at the hinge edge, nails, curled terminal.
                b.cyl(M::Iron, {-w * .5f, y - .045f, 0}, {-w * .5f, y + .045f, 0}, .009f, .009f, 8, 22);
                for (int k = 0; k < 5; ++k) b.stud(M::Iron, {-w * .5f + .06f + k * len * .4f, y, fz + .004f}, {0, 0, 1}, .008f, 22);
                strapCurl(b, {-w * .5f + 2.f * len, y, 0}, 1.f, fz, .007f);
            }
        }
        ringPull(b, {w * .5f - .15f, 1.05f, lt * .5f + .004f}, 1.f);
    }
    if (b.fine()) {
        b.beam(M::Wood, {-w * .5f + .12f, .42f, bz}, {w * .5f - .12f, H - .47f, bz}, .0125f, .05f, 23, {0, 0, 1});
        ringPull(b, {w * .5f - .15f, 1.05f, -lt * .5f - .029f}, -1.f);
        // Lock plate with keyhole; a small grilled speaking window.
        b.box(M::Iron, {w * .5f - .15f, .9f, fz}, {.04f, .055f, .003f}, 24);
        b.dye = {.15f, .15f, .15f};
        b.box(M::Iron, {w * .5f - .15f, .89f, fz + .003f}, {.005f, .014f, .001f}, 25);
        b.dye = {1, 1, 1};
        for (int k = -1; k <= 1; ++k) {
            b.box(M::Iron, {k * .05f, 1.55f, fz + .004f}, {.006f, .09f, .006f}, 26);
            b.box(M::Iron, {0, 1.55f + k * .06f, fz + .01f}, {.08f, .006f, .006f}, 26);
        }
        b.box(M::Iron, {0, 1.55f, fz}, {.1f, .11f, .002f}, 27);
    }
    b.socket("handle_front", {w * .5f - .15f, 1.f, lt * .5f + .06f});
    b.socket("handle_back", {w * .5f - .15f, 1.f, -lt * .5f - .06f}, {0, 0, -1});
    b.socket("hinge", {-W * .5f, H * .5f, 0}, {0, 1, 0});
    b.socket("opening", {0, H * .5f, 0});
}

void archedDoor(Builder& b) {
    const float W = b.v(1.1f, .08f), Hs = b.v(1.75f, .06f), R = W * .5f, st = .26f, fd = .45f, lt = .06f;
    b.parts[0].name = "frame";
    // Stone jambs, block courses with alternating bond at LOD 0.
    const int courses = b.fine() ? std::max(3, static_cast<int>(Hs / .36f)) : 1;
    const float ch = Hs / courses, g = b.fine() ? .006f : 0.f;
    for (float s : {-1.f, 1.f}) {
        for (int k = 0; k < courses; ++k) {
            const float bw = (b.fine() && (k % 2)) ? st * 1.25f : st;
            const unsigned salt = static_cast<unsigned>(k * 2 + (s > 0));
            b.box(M::Stone, {s * (R + bw * .5f), ch * (k + .5f), 0}, {bw * .5f - g, ch * .5f - g, fd * .5f + .004f * b.hashUnit(salt, 3)}, salt);
        }
        b.collider({s * (R + st * .5f), Hs * .5f, 0}, {st * .5f, Hs * .5f, fd * .5f});
        if (b.fine()) {
            b.box(M::Stone, {s * (R + st * .55f), Hs + .02f, 0}, {st * .6f, .02f, fd * .5f + .025f}, 20); // impost
            b.box(M::Stone, {s * (R + st * .55f), .1f, 0}, {st * .6f, .1f, fd * .5f + .02f}, 21);         // plinth
        }
    }
    const int vous = b.fine() ? 11 : b.mid() ? 7 : 5;
    const float da = b.fine() ? .006f / R : 0.f;
    for (int k = 0; k < vous; ++k) {
        const float a0 = kPi * k / vous + da, a1 = kPi * (k + 1) / vous - da;
        const bool key = k == vous / 2;
        const float ro = R + st + (key ? .08f : 0.f);
        Poly q{{R * dm::cos(a0), R * dm::sin(a0)}, {ro * dm::cos(a0), ro * dm::sin(a0)},
               {ro * dm::cos(a1), ro * dm::sin(a1)}, {R * dm::cos(a1), R * dm::sin(a1)}};
        b.prism(M::Stone, at({0, Hs, 0}), q, fd * .5f + (key && b.fine() ? .03f : 0.f), 30 + k);
    }
    if (b.fine()) {
        // Hood moulding following the arch.
        const int n = 16;
        for (int k = 0; k < n; ++k) {
            const float a0 = kPi * k / n - (k == 0 ? .08f : 0.f), a1 = kPi * (k + 1) / n + (k == n - 1 ? .08f : 0.f);
            const float ri = R + st + .005f, ro = ri + .06f;
            Poly q{{ri * dm::cos(a0), ri * dm::sin(a0)}, {ro * dm::cos(a0), ro * dm::sin(a0)},
                   {ro * dm::cos(a1), ro * dm::sin(a1)}, {ri * dm::cos(a1), ri * dm::sin(a1)}};
            Frame hood = at({0, Hs, fd * .5f + .02f});
            b.prism(M::Stone, hood, q, .03f, 60);
        }
    }
    b.collider({0, Hs + R * .85f, 0}, {R + st, R * .15f + st * .5f, fd * .5f});
    b.box(M::Stone, {0, .012f, 0}, {R, .012f, fd * .5f}, 50);

    b.part("leaf", PropJoint::Hinge, {-R + .01f, 0, 0}, {0, 1, 0}, 0.f, 1.6f);
    const float r = R - .01f;
    Poly arch{{-r, .02f}, {r, .02f}, {r, Hs}};
    const int arc = std::max(4, b.rs());
    for (int i = 1; i < arc; ++i) {
        const float a = kPi * i / arc;
        arch.push_back({r * dm::cos(a), Hs + r * dm::sin(a)});
    }
    arch.push_back({-r, Hs});
    const int planks = b.mid() ? 5 : 1;
    const float pw = 2.f * r / planks, gap = b.fine() ? .003f : 0.f;
    for (int i = 0; i < planks; ++i)
        b.prism(M::Wood, at({0, 0, b.fine() ? .003f * b.jit(70 + i) : 0.f}), clipX(arch, -r + pw * i + gap, -r + pw * (i + 1) - gap), lt * .5f, 60 + i);
    b.collider({0, (Hs + r) * .5f, 0}, {r, (Hs + r) * .5f, lt * .5f + .02f});
    const float fz = lt * .5f + .004f;
    if (b.mid()) {
        for (float y : {.35f, 1.f, Hs - .1f}) {
            b.box(M::Iron, {-r + .8f * r, y, fz}, {.8f * r, .025f, .004f}, 70);
            if (b.fine()) {
                for (int k = 0; k < 7; ++k) b.stud(M::Iron, {-r + .08f + k * .25f * r, y, fz + .004f}, {0, 0, 1}, .011f, 71);
                strapCurl(b, {-r + 1.6f * r, y, 0}, 1.f, fz, .008f);
                b.cyl(M::Iron, {-r, y - .05f, 0}, {-r, y + .05f, 0}, .009f, .009f, 8, 72);
            }
        }
        if (b.fine()) {
            // Studded field between the straps.
            for (int row = 0; row < 4; ++row) for (int col = 0; col < 5; ++col)
                b.stud(M::Iron, {-r + pw * (col + .5f), row < 2 ? .55f + .2f * row : 1.25f + .2f * (row - 2), lt * .5f}, {0, 0, 1}, .009f, 73);
            b.stud(M::Iron, {0, Hs + r * .55f, lt * .5f}, {0, 0, 1}, .03f, 74);
            b.box(M::Iron, {r - .2f, .9f, fz}, {.045f, .06f, .003f}, 75);
        }
        ringPull(b, {r - .2f, 1.12f, lt * .5f + .004f}, 1.f);
    }
    b.socket("handle_front", {r - .2f, 1.07f, lt * .5f + .06f});
    b.socket("hinge", {-R, Hs * .5f, 0}, {0, 1, 0});
    b.socket("opening", {0, Hs * .5f, 0});
}

void trapdoor(Builder& b) {
    const float W = b.v(.9f, .1f), D = b.v(.9f, .1f), t = .07f, fw = .08f;
    b.parts[0].name = "frame";
    for (float s : {-1.f, 1.f}) {
        b.box(M::Wood, {0, t * .5f, s * (D * .5f + fw * .5f)}, {W * .5f + fw, t * .5f, fw * .5f}, 1);
        b.collider({0, t * .5f, s * (D * .5f + fw * .5f)}, {W * .5f + fw, t * .5f, fw * .5f});
        b.box(M::Wood, {s * (W * .5f + fw * .5f), t * .5f, 0}, {fw * .5f, t * .5f, D * .5f}, 2);
        b.collider({s * (W * .5f + fw * .5f), t * .5f, 0}, {fw * .5f, t * .5f, D * .5f});
        if (b.fine()) for (float k : {-1.f, 0.f, 1.f}) {
            b.stud(M::Iron, {k * W * .4f, t, s * (D * .5f + fw * .5f)}, {0, 1, 0}, .008f, 3);
            b.stud(M::Iron, {s * (W * .5f + fw * .5f), t, k * D * .4f}, {0, 1, 0}, .008f, 3);
        }
    }
    b.part("lid", PropJoint::Hinge, {0, t, -D * .5f + .005f}, {-1, 0, 0}, 0.f, 1.9f);
    const int planks = b.mid() ? 4 : 1;
    const float w = W - .01f, pw = w / planks, gap = b.fine() ? .003f : 0.f;
    for (int i = 0; i < planks; ++i)
        b.box(M::Wood, {-w * .5f + pw * (i + .5f), t - .02f + (b.fine() ? .0015f * b.jit(10 + i) : 0.f), 0},
              {pw * .5f - gap, .02f, D * .5f - .005f}, 10 + i);
    b.collider({0, t - .02f, 0}, {w * .5f, .02f, D * .5f});
    if (b.mid()) {
        for (float z : {-D * .3f, D * .3f}) b.box(M::Wood, {0, t - .0525f, z}, {w * .5f - .05f, .0125f, .04f}, 20);
        for (float x : {-W * .3f, W * .3f}) {
            b.box(M::Iron, {x, t + .003f, -D * .5f + .2f}, {.022f, .003f, .2f}, 21);
            if (b.fine()) {
                for (int k = 0; k < 4; ++k) b.stud(M::Iron, {x, t + .006f, -D * .5f + .05f + k * .1f}, {0, 1, 0}, .007f, 21);
                auto curl = Builder::spiral({x, t + .006f, -D * .5f + .43f}, {0, 0, -1}, {1, 0, 0}, .03f, .006f, 0, kTwoPi * .85f, 12);
                b.tube(M::Iron, curl, {.006f}, 5, 21);
            }
        }
        if (b.fine()) b.cyl(M::Iron, {0, t + .002f, D * .5f - .12f}, {0, t + .006f, D * .5f - .12f}, .04f, .036f, 10, 22);
        b.torus(M::Iron, at({0, t + .009f, D * .5f - .12f}), .045f, .006f, b.rs(), 5, 22);
        if (b.fine()) for (float x : {-w * .5f + .02f, w * .5f - .02f})
            b.box(M::Iron, {x, t + .002f, 0}, {.018f, .002f, D * .5f - .02f}, 23);
    }
    b.socket("handle", {0, t, D * .5f - .12f}, {0, 1, 0});
    b.socket("hinge", {0, t, -D * .5f}, {1, 0, 0});
    b.socket("opening", {0, 0, 0}, {0, -1, 0});
}

void portcullis(Builder& b) {
    const float W = b.v(2.f, .08f), H = b.v(2.6f, .06f), pw = .35f;
    b.parts[0].name = "frame";
    for (float s : {-1.f, 1.f}) {
        b.ashlar({s * (W * .5f + pw * .5f), H * .5f, 0}, {pw * .5f, H * .5f, .3f}, .32f, pw, 1 + (s > 0) * 500);
        b.collider({s * (W * .5f + pw * .5f), H * .5f, 0}, {pw * .5f, H * .5f, .3f});
        if (b.fine()) {
            // Groove the grille runs in and a guard plinth.
            b.dye = {.45f, .45f, .45f};
            b.box(M::Stone, {s * (W * .5f + .005f), H * .5f, 0}, {.006f, H * .5f, .05f}, 2);
            b.dye = {1, 1, 1};
            b.box(M::Stone, {s * (W * .5f + pw * .5f), .12f, 0}, {pw * .5f + .03f, .12f, .33f}, 3);
        }
    }
    // Gatehouse headwall: as tall as the travel, so the raised grille disappears into it.
    const float wall = H - .2f;
    b.ashlar({0, H + wall * .5f, 0}, {W * .5f + pw, wall * .5f, .3f}, .3f, .55f, 1000);
    b.collider({0, H + wall * .5f, 0}, {W * .5f + pw, wall * .5f, .3f});
    if (b.mid()) b.box(M::Stone, {0, H + .06f, .31f}, {W * .5f + pw, .06f, .02f}, 4);
    if (b.fine()) {
        // Corbelled string course and machicolation-like corbels near the top.
        b.box(M::Stone, {0, H + wall - .1f, .33f}, {W * .5f + pw + .02f, .05f, .04f}, 5);
        for (int k = 0; k < 7; ++k)
            b.box(M::Stone, {-W * .5f - pw + .2f + k * (W + 2.f * pw - .4f) / 6.f, H + wall - .2f, .33f}, {.06f, .05f, .035f}, 6);
    }

    b.part("grille", PropJoint::Slide, {0, 0, 0}, {0, 1, 0}, 0.f, H - .3f);
    const int n = b.detail == 2 ? 5 : 7;
    for (int i = 0; i < n; ++i) {
        const float x = -W * .5f + .12f + i * (W - .24f) / (n - 1);
        b.box(M::Wood, {x, (.12f + H + .1f) * .5f, 0}, {.035f, (H + .1f - .12f) * .5f, .035f}, 10 + i);
        if (b.fine()) {
            b.cyl(M::Iron, {x, .16f, 0}, {x, 0, 0}, .045f, .003f, 4, 30);
            b.box(M::Iron, {x, .19f, 0}, {.039f, .03f, .039f}, 30);
        } else {
            b.cyl(M::Iron, {x, .14f, 0}, {x, 0, 0}, .04f, .004f, b.rs(2), 30);
        }
    }
    const int m = b.detail == 2 ? 3 : 5;
    for (int j = 0; j < m; ++j) {
        const float y = .35f + j * (H - .5f) / (m - 1);
        b.box(M::Wood, {0, y, .06f}, {W * .5f - .06f, .03f, .025f}, 20 + j);
        if (b.fine()) {
            b.box(M::Wood, {0, y, -.06f}, {W * .5f - .06f, .03f, .025f}, 25 + j);
            for (int i = 0; i < n; ++i) {
                const float x = -W * .5f + .12f + i * (W - .24f) / (n - 1);
                b.box(M::Iron, {x, y, .0f}, {.042f, .036f, .088f}, 31);
                b.stud(M::Iron, {x, y, .088f}, {0, 0, 1}, .014f, 31);
            }
        }
    }
    b.collider({0, (H + .1f) * .5f, .02f}, {W * .5f, (H + .1f) * .5f, .07f});
    b.socket("winch", {0, H + wall, 0}, {0, 1, 0});
    b.socket("opening", {0, H * .5f, 0});
}

// ---------------------------------------------------------------- tools (lying along +X)
void hammer(Builder& b) {
    const float Lh = b.v(.34f, .1f), hz = b.v(.065f, .12f), hy = .025f;
    if (b.fine()) {
        b.turned(M::Wood, {-Lh * .5f, hy, 0}, {Lh * .5f, hy, 0},
                 {{0, .015f}, {.04f, .018f}, {.25f, .017f}, {.6f, .013f}, {.9f, .014f}, {1, .015f}}, b.rs(2), 1);
        for (int k = 0; k < 5; ++k) // leather grip binding
            b.torus(M::Leather, rotZ({-Lh * .42f + k * .018f, hy, 0}, kPi * .5f), .0175f, .003f, 10, 4, 6);
    } else {
        b.cyl(M::Wood, {-Lh * .5f, hy, 0}, {Lh * .5f, hy, 0}, .017f, .015f, b.rs(2), 1);
    }
    b.box(M::Iron, {Lh * .5f, hy, hz * .2f}, {.024f, hy, hz * .8f}, 2);
    if (b.mid()) {
        b.turned(M::Iron, {Lh * .5f, hy, hz}, {Lh * .5f, hy, hz + .016f}, {{0, .02f}, {.4f, .024f}, {1, .022f}}, b.rs(2), 3);
        if (b.fine()) {
            // Split claw curving back.
            for (float s : {-1.f, 1.f}) {
                std::vector<Vec3> pts;
                for (int i = 0; i <= 6; ++i) {
                    const float t = i / 6.f;
                    pts.push_back({Lh * .5f + s * .01f, hy - .004f * t - .006f * t * t, -hz * .6f - .06f * t});
                }
                b.tube(M::Iron, pts, {.011f, .01f, .009f, .008f, .006f, .004f, .002f}, 6, 4);
            }
        } else {
            b.box(M::Iron, {Lh * .5f, hy, -hz * .6f - .015f}, {.017f, .01f, .015f}, 4);
        }
    }
    if (b.fine()) b.box(M::Wood, {Lh * .5f, hy * 2.f + .002f, hz * .2f}, {.01f, .002f, .012f}, 5);
    b.socket("grip", {-Lh * .3f, hy, 0}, {1, 0, 0});
    b.socket("strike", {Lh * .5f, hy, hz + .016f});
}

void axe(Builder& b) {
    const float Lh = b.v(.75f, .1f), r = .018f, y = r * 1.3f;
    const float hx = Lh * .5f - .035f;
    if (b.fine()) {
        // Curved haft with a swelled butt.
        std::vector<Vec3> pts;
        std::vector<float> radii;
        for (int i = 0; i <= 12; ++i) {
            const float t = i / 12.f;
            pts.push_back({-Lh * .5f + Lh * t, y, .02f * dm::sin(kPi * t * 1.3f) - .01f * t});
            radii.push_back(r * (t < .08f ? 1.25f - t * 2.f : .95f + .1f * t));
        }
        b.tube(M::Wood, pts, radii, b.rs(2), 1);
        for (int k = 0; k < 6; ++k)
            b.torus(M::Leather, rotZ({-Lh * .38f + k * .022f, y, .02f * dm::sin(kPi * (.12f + k * .03f) * 1.3f)}, kPi * .5f), r * 1.02f, .0035f, 10, 4, 2);
    } else {
        b.cyl(M::Wood, {-Lh * .5f, y, 0}, {Lh * .5f, y, 0}, r * 1.05f, r * .95f, b.rs(2), 1);
    }
    b.box(M::Iron, {hx, y, 0}, {.035f, y, .028f}, 3);
    Frame f; f.o = {hx, .008f, .02f}; f.x = {1, 0, 0}; f.y = {0, 0, 1}; f.z = {0, -1, 0};
    if (b.fine()) {
        // Bearded blade: narrow neck, flaring cheek, bright honed edge.
        b.prism(M::Iron, f, {{-.022f, 0}, {.022f, 0}, {.03f, .07f}, {-.03f, .07f}}, .008f, 4);
        b.prism(M::Iron, f, {{-.03f, .07f}, {.03f, .07f}, {.08f, .15f}, {.05f, .175f}, {-.09f, .17f}, {-.07f, .12f}}, .006f, 4);
        b.dye = {1.9f, 1.9f, 1.85f};
        b.prism(M::Iron, f, {{.05f, .172f}, {.08f, .147f}, {.088f, .156f}, {.055f, .182f}}, .003f, 5);
        b.prism(M::Iron, f, {{-.09f, .165f}, {.05f, .172f}, {.055f, .182f}, {-.09f, .178f}}, .003f, 5);
        b.dye = {1, 1, 1};
    } else {
        b.prism(M::Iron, f, {{-.022f, 0}, {.022f, 0}, {.07f, .15f}, {0, .17f}, {-.06f, .15f}}, .007f, 4);
    }
    if (b.mid()) b.box(M::Iron, {hx, y, -.04f}, {.025f, y * .9f, .014f}, 5);
    b.socket("grip", {-Lh * .3f, y, 0}, {1, 0, 0});
    b.socket("edge", {hx, .008f, .19f});
}

void pitchfork(Builder& b) {
    const float Lh = b.v(1.4f, .08f), r = .017f, y = r * 1.25f;
    b.cyl(M::Wood, {-Lh * .5f, y, 0}, {Lh * .5f - .04f, y, 0}, r, r, b.rs(2), 1);
    if (b.mid()) b.turned(M::Iron, {Lh * .5f - .12f, y, 0}, {Lh * .5f + .03f, y, 0},
                          {{0, y * .9f}, {.15f, y}, {.85f, y}, {1, y * .8f}}, b.rs(2), 2);
    if (b.fine()) {
        // Forged tines: curved, tapering, from a bowed crossbar.
        std::vector<Vec3> bar;
        for (int i = 0; i <= 8; ++i) {
            const float z = -.11f + .22f * i / 8.f;
            bar.push_back({Lh * .5f + .03f + .025f * (z / .11f) * (z / .11f), y, z});
        }
        b.tube(M::Iron, bar, {.009f}, 6, 3);
        for (float z0 : {-.11f, 0.f, .11f}) {
            std::vector<Vec3> pts;
            std::vector<float> radii;
            const float x0 = Lh * .5f + .03f + .025f * (z0 / .11f) * (z0 / .11f);
            for (int i = 0; i <= 8; ++i) {
                const float t = i / 8.f;
                pts.push_back({x0 + .32f * t, y + .03f * t * t, z0 * (1.f - .25f * t)});
                radii.push_back(.009f * (1.f - .85f * t));
            }
            b.tube(M::Iron, pts, radii, 6, 4);
        }
        b.box(M::Iron, {Lh * .5f - .2f, y, 0}, {.004f, y * .99f, y * .99f}, 5);
    } else {
        b.box(M::Iron, {Lh * .5f + .03f, y, 0}, {.015f, .012f, .1f}, 3);
        for (float z : {-.09f, 0.f, .09f})
            b.cyl(M::Iron, {Lh * .5f + .03f, y, z}, {Lh * .5f + .34f, y + .006f, z}, .009f, .002f, b.rs(3), 4);
    }
    b.socket("grip", {-Lh * .2f, y, 0}, {1, 0, 0});
    b.socket("tip", {Lh * .5f + .34f, y, 0}, {1, 0, 0});
}

void shovel(Builder& b) {
    const float Lh = b.v(.95f, .08f), r = .0198f;
    b.cyl(M::Wood, {-Lh * .5f, r, 0}, {Lh * .5f, r, 0}, r / 1.1f, r, b.rs(2), 1);
    if (b.fine()) {
        // Turned T-grip, wooden blade with rounded shoulders and an iron shoe.
        b.turned(M::Wood, {-Lh * .5f - .02f, r, -.075f}, {-Lh * .5f - .02f, r, .075f},
                 {{0, .014f}, {.1f, .018f}, {.5f, .016f}, {.9f, .018f}, {1, .014f}}, b.rs(2), 2);
        Frame f; f.o = {Lh * .5f, .012f, 0}; f.x = {1, 0, 0}; f.y = {0, 0, 1}; f.z = {0, -1, 0};
        Poly blade{{-.02f, -.03f}, {-.02f, .03f}, {0.f, .07f}, {.03f, .1f}, {.08f, .115f}, {.28f, .115f}, {.28f, -.115f},
                   {.08f, -.115f}, {.03f, -.1f}, {0.f, -.07f}};
        std::reverse(blade.begin(), blade.end());
        b.prism(M::Wood, f, blade, .012f, 3);
        b.box(M::Iron, {Lh * .5f + .29f, .013f, 0}, {.022f, .013f, .118f}, 4);
        for (float s : {-1.f, 1.f}) b.box(M::Iron, {Lh * .5f + .2f, .013f, s * .114f}, {.09f, .013f, .006f}, 5);
        for (int k = -2; k <= 2; ++k) b.stud(M::Iron, {Lh * .5f + .27f, .026f, k * .045f}, {0, 1, 0}, .005f, 6);
    } else {
        b.cyl(M::Wood, {-Lh * .5f - .02f, r, -.07f}, {-Lh * .5f - .02f, r, .07f}, .016f, .016f, b.rs(2), 2);
        b.box(M::Wood, {Lh * .5f + .14f, .012f, 0}, {.15f, .012f, .115f}, 3);
        if (b.mid()) b.box(M::Iron, {Lh * .5f + .29f, .013f, 0}, {.02f, .013f, .12f}, 4);
    }
    b.socket("grip", {-Lh * .5f - .02f, r, 0}, {1, 0, 0});
    b.socket("edge", {Lh * .5f + .31f, .012f, 0}, {1, 0, 0});
}

void anvil(Builder& b) {
    const float Hs = b.v(.5f, .1f);
    Builder::LatheOpts bark; bark.capStart = true; bark.wobble = .05f; bark.folds = b.fine() ? .025f : 0.f;
    const std::vector<Vec2> stump = b.fine()
        ? std::vector<Vec2>{{.29f, 0}, {.27f, .03f}, {.25f, .08f}, {.245f, .2f}, {.24f, .35f}, {.24f, Hs}}
        : std::vector<Vec2>{{.27f, 0}, {.25f, .06f}, {.24f, Hs}};
    b.dye = {.72f, .64f, .56f}; // weathered bark
    b.lathe(M::Wood, at({}), stump, b.rs(), 1, bark);
    // End grain: lighter heartwood rings on the top.
    Builder::LatheOpts top; top.capEnd = true; top.wobble = .05f;
    b.dye = {1.25f, 1.15f, 1.f};
    b.lathe(M::Wood, at({}), {{.24f, Hs}, {.235f, Hs}}, b.rs(), 1, top);
    if (b.fine()) for (int k = 1; k <= 3; ++k) {
        b.dye = k % 2 ? Vec3{1.05f, .98f, .9f} : Vec3{1.3f, 1.2f, 1.05f};
        Builder::LatheOpts ring; ring.capEnd = true; ring.wobble = .05f;
        b.lathe(M::Wood, at({}), {{.24f - .055f * k, Hs + .0005f * k}, {.235f - .055f * k, Hs + .0005f * k}}, b.rs(), 1, ring);
    }
    b.dye = {1, 1, 1};
    if (b.mid()) {
        Builder::LatheOpts band; band.wobble = .05f;
        b.lathe(M::Iron, at({}), {{.247f, .1f}, {.26f, .105f}, {.26f, .135f}, {.247f, .14f}}, b.rs(), 2, band);
    }
    const float y0 = Hs;
    if (b.fine()) {
        // Feet, hourglass waist, chamfered face, curved horn, step and hardy/pritchel holes.
        for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
            b.box(M::Iron, {sx * .12f, y0 + .02f, sz * .085f}, {.05f, .02f, .04f}, 3);
        const Frame waist = at({0, y0 + .04f, 0});
        b.prism(M::Iron, waist, {{-.17f, 0}, {.17f, 0}, {.09f, .07f}, {-.09f, .07f}}, .06f, 3);
        b.prism(M::Iron, waist, {{-.09f, .07f}, {.09f, .07f}, {.17f, .13f}, {-.17f, .13f}}, .055f, 3);
        b.box(M::Iron, {0, y0 + .21f, 0}, {.2f, .05f, .075f}, 3);
        b.dye = {1.5f, 1.5f, 1.5f};
        b.box(M::Iron, {-.02f, y0 + .262f, 0}, {.17f, .002f, .07f}, 3);
        b.dye = {1, 1, 1};
        b.box(M::Iron, {.22f, y0 + .2f, 0}, {.03f, .04f, .06f}, 3);
        std::vector<Vec3> horn;
        std::vector<float> radii;
        for (int i = 0; i <= 10; ++i) {
            const float t = i / 10.f;
            horn.push_back({.24f + .2f * t, y0 + .225f + .02f * t - .03f * t * t, 0});
            radii.push_back(.05f * (1.f - t) + .004f);
        }
        b.tube(M::Iron, horn, radii, b.rs(), 4);
        b.box(M::Iron, {-.24f, y0 + .23f, 0}, {.05f, .03f, .055f}, 5);
        b.dye = {.15f, .15f, .15f};
        b.box(M::Iron, {-.15f, y0 + .263f, 0}, {.013f, .001f, .013f}, 6);
        b.box(M::Iron, {-.09f, y0 + .263f, .03f}, {.006f, .001f, .006f}, 6);
        b.dye = {1, 1, 1};
        for (int k = 0; k < 4; ++k) {
            const float a = kTwoPi * k / 4.f + .4f;
            b.stud(M::Iron, {.26f * dm::cos(a), .12f, .26f * dm::sin(a)}, {dm::cos(a), 0, dm::sin(a)}, .008f, 7);
        }
    } else {
        b.box(M::Iron, {0, y0 + .04f, 0}, {.16f, .04f, .12f}, 3);
        b.box(M::Iron, {0, y0 + .12f, 0}, {.09f, .04f, .07f}, 3);
        b.box(M::Iron, {0, y0 + .21f, 0}, {.2f, .05f, .075f}, 3);
        b.cyl(M::Iron, {.2f, y0 + .22f, 0}, {.42f, y0 + .24f, 0}, .055f, .008f, b.rs(), 4);
        if (b.mid()) b.box(M::Iron, {-.24f, y0 + .225f, 0}, {.04f, .035f, .06f}, 5);
    }
    b.socket("work_surface", {0, y0 + .26f, 0}, {0, 1, 0});
    b.socket("horn", {.44f, y0 + .22f, 0}, {1, 0, 0});
}

// ---------------------------------------------------------------- containers
void barrel(Builder& b) {
    const float H = b.v(.9f, .08f), r0 = b.v(.27f, .08f), rb = r0 * 1.22f, ri = r0 - .015f;
    auto radius = [&](float y) { return r0 + (rb - r0) * dm::sin(kPi * y / H); };
    const int rows = b.fine() ? 10 : b.mid() ? 6 : 4;
    std::vector<Vec2> outer;
    for (int i = 0; i <= rows; ++i) { const float y = H * i / rows; outer.push_back({radius(y), y}); }
    if (b.mid()) {
        std::vector<Vec2> path{{ri, .03f}, {ri, 0}};
        path.insert(path.end(), outer.begin(), outer.end());
        path.push_back({ri, H}); path.push_back({ri, H - .03f});
        if (b.fine()) {
            const int staves = 18;
            for (int k = 0; k < staves; ++k) {
                Builder::LatheOpts o; o.a0 = kTwoPi * k / staves + .004f; o.a1 = kTwoPi * (k + 1) / staves - .004f;
                o.scale = 1.f + .004f * b.jit(300 + k);
                b.lathe(M::Wood, at({}), path, 3, 1 + k, o);
            }
            b.dye = {.35f, .3f, .27f}; // dark seams between the staves
            Builder::LatheOpts in; in.scale = .992f;
            b.lathe(M::Wood, at({}), outer, 18, 0, in);
            b.dye = {1, 1, 1};
        } else {
            b.lathe(M::Wood, at({}), path, b.rs(), 1);
        }
        if (b.fine()) {
            // Head boards and a wooden bung.
            const float hy = H - .03f;
            Frame top; top.o = {0, hy, 0}; top.x = {1, 0, 0}; top.y = {0, 0, -1}; top.z = {0, 1, 0};
            for (int k = 0; k < 3; ++k) {
                const float z0 = -ri + 2.f * ri * k / 3.f + .003f, z1 = -ri + 2.f * ri * (k + 1) / 3.f - .003f;
                Poly board; // circle slice in (x, -z), counter-clockwise
                for (int i = 6; i >= 0; --i) {
                    const float z = z0 + (z1 - z0) * i / 6.f;
                    board.push_back({std::sqrt(std::max(0.f, ri * ri - z * z)) - .002f, -z});
                }
                for (int i = 0; i <= 6; ++i) {
                    const float z = z0 + (z1 - z0) * i / 6.f;
                    board.push_back({-std::sqrt(std::max(0.f, ri * ri - z * z)) + .002f, -z});
                }
                b.prism(M::Wood, top, board, .006f, 200 + k);
            }
            b.cyl(M::Wood, {0, .03f, 0}, {0, hy - .006f, 0}, ri, ri, b.rs(), 20);
            b.turned(M::Wood, {0, H * .5f, rb - .012f}, {0, H * .5f, rb + .015f}, {{0, .026f}, {.5f, .028f}, {.8f, .024f}, {1, .02f}}, 8, 22);
            b.turned(M::Wood, {0, .1f, radius(.1f) - .01f}, {0, .1f, radius(.1f) + .05f}, {{0, .016f}, {.5f, .014f}, {.8f, .02f}, {1, .02f}}, 8, 23);
        } else {
            b.cyl(M::Wood, {0, .03f, 0}, {0, H - .03f, 0}, ri, ri, b.rs(), 20);
        }
    } else {
        Builder::LatheOpts caps; caps.capStart = caps.capEnd = true;
        b.lathe(M::Wood, at({}), outer, b.rs(), 1, caps);
    }
    std::vector<float> hoops = b.mid() ? std::vector<float>{.05f, H * .27f, H * .73f, H - .05f}
                                       : std::vector<float>{H * .27f, H * .73f};
    for (float y : hoops) {
        const float y0 = y - .018f, y1 = y + .018f, rr = std::max(radius(y0), radius(y1)) + .001f;
        b.lathe(M::Iron, at({}), {{rr, y0}, {rr + .006f, y0 + .004f}, {rr + .006f, y1 - .004f}, {rr, y1}}, b.rs(), 21);
        if (b.fine()) for (int k = 0; k < 3; ++k) {
            const float a = kTwoPi * k / 3.f + y * 7.f;
            b.stud(M::Iron, {(rr + .006f) * dm::cos(a), y, (rr + .006f) * dm::sin(a)}, {dm::cos(a), 0, dm::sin(a)}, .005f, 21);
        }
    }
    b.cylindrical = true;
    b.socket("top", {0, H, 0}, {0, 1, 0});
    b.socket("tap", {0, .1f, radius(.1f) + .05f});
}

void chest(Builder& b) {
    const float W = b.v(.9f, .1f), D = b.v(.5f, .1f), Hb = b.v(.42f, .08f);
    const float y0 = b.mid() ? .03f : 0.f;
    const int planks = b.fine() ? 3 : 1;
    const float ph = (Hb - y0) / planks, gap = b.fine() ? .002f : 0.f;
    for (int i = 0; i < planks; ++i)
        b.box(M::Wood, {0, y0 + ph * (i + .5f), b.fine() ? .002f * b.jit(400 + i) : 0.f}, {W * .5f, ph * .5f - gap, D * .5f}, 1 + i);
    const float fz = D * .5f + .004f;
    if (b.mid()) {
        for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
            b.box(M::Wood, {sx * (W * .5f - .045f), .015f, sz * (D * .5f - .045f)}, {.045f, .015f, .045f}, 5);
        for (float x : {-W * .3f, W * .3f}) for (float s : {-1.f, 1.f}) {
            b.box(M::Iron, {x, (Hb + y0) * .5f, s * fz}, {.025f, (Hb - y0) * .5f, .004f}, 6);
            if (b.fine()) for (int k = 0; k < 4; ++k)
                b.stud(M::Iron, {x, y0 + .05f + k * (Hb - y0 - .1f) / 3.f, s * (fz + .004f)}, {0, 0, s}, .008f, 6);
        }
        b.box(M::Iron, {0, Hb - .07f, D * .5f + .006f}, {.05f, .06f, .006f}, 7);
    }
    if (b.fine()) {
        b.dye = {.15f, .15f, .15f};
        b.box(M::Iron, {0, Hb - .09f, D * .5f + .0125f}, {.005f, .012f, .001f}, 8);
        b.dye = {1, 1, 1};
        for (float s : {-1.f, 1.f}) {
            b.box(M::Iron, {s * (W * .5f + .004f), Hb - .1f, 0}, {.004f, .025f, .04f}, 9);
            b.torus(M::Iron, rotZ({s * (W * .5f + .012f), Hb - .15f, 0}, -kPi * .5f), .04f, .006f, b.rs(), 5, 9);
            // L-shaped corner irons with nails, front and back.
            for (float sz : {-1.f, 1.f}) {
                const float cz = sz * (D * .5f + .004f);
                b.box(M::Iron, {s * (W * .5f - .05f), y0 + .045f, cz}, {.05f, .015f, .004f}, 10);
                b.box(M::Iron, {s * (W * .5f - .015f), y0 + .09f, cz}, {.015f, .06f, .004f}, 10);
                b.box(M::Iron, {s * (W * .5f - .05f), Hb - .03f, cz}, {.05f, .015f, .004f}, 10);
                b.stud(M::Iron, {s * (W * .5f - .07f), y0 + .045f, cz + sz * .004f}, {0, 0, sz}, .007f, 10);
                b.stud(M::Iron, {s * (W * .5f - .015f), y0 + .12f, cz + sz * .004f}, {0, 0, sz}, .007f, 10);
            }
        }
    }
    b.part("lid", PropJoint::Hinge, {0, Hb, -D * .5f}, {-1, 0, 0}, 0.f, 1.95f);
    b.box(M::Wood, {0, Hb + .02f, 0}, {W * .5f + .01f, .02f, D * .5f + .01f}, 11);
    const float th = .8f, half = D * .5f + .01f, Rr = half / dm::sin(th), yc = -Rr * dm::cos(th);
    auto segment = [&](float rad, int n) {
        Poly poly;
        for (int k = 0; k <= n; ++k) {
            const float a = kPi * .5f - th + 2.f * th * k / n;
            poly.push_back({rad * dm::cos(a), yc + rad * dm::sin(a)});
        }
        return poly;
    };
    Frame lf; lf.o = {0, Hb + .04f, 0}; lf.x = {0, 0, 1}; lf.y = {0, 1, 0}; lf.z = {-1, 0, 0};
    const int na = b.fine() ? 14 : b.mid() ? 6 : 3;
    b.prism(M::Wood, lf, segment(Rr, na), W * .5f + .01f, 12);
    if (b.mid()) {
        for (float x : {-W * .3f, W * .3f}) {
            Frame sf = lf; sf.o.x = x;
            b.prism(M::Iron, sf, segment(Rr + .006f, na), .025f, 13);
            if (b.fine()) for (int k = 1; k < na; k += 2) {
                const float a = kPi * .5f - th + 2.f * th * k / na;
                const Vec3 n{0, dm::sin(a), dm::cos(a)};
                b.stud(M::Iron, {x, Hb + .04f + yc + (Rr + .006f) * dm::sin(a), (Rr + .006f) * dm::cos(a)}, n, .008f, 13);
            }
        }
        b.box(M::Iron, {0, Hb - .01f, D * .5f + .012f}, {.02f, .05f, .004f}, 14);
    }
    if (b.fine()) {
        // Hanging padlock on the hasp.
        b.box(M::Iron, {0, Hb - .1f, D * .5f + .03f}, {.03f, .028f, .01f}, 15);
        b.torus(M::Iron, rotX({0, Hb - .07f, D * .5f + .03f}, kPi * .5f), .02f, .004f, 10, 4, 15, kPi, kTwoPi);
        for (float x : {-W * .5f - .01f, W * .5f + .01f}) {
            Frame ef = lf; ef.o.x = x - (x > 0 ? .004f : -.004f);
            b.prism(M::Iron, ef, segment(Rr + .004f, na), .004f, 16);
        }
    }
    b.socket("interaction", {0, Hb * .7f, D * .5f + .1f});
    b.socket("lock", {0, Hb - .07f, D * .5f + .012f});
    b.socket("contents", {0, .1f, 0}, {0, 1, 0});
}

void crate(Builder& b) {
    const float S = b.v(.6f, .12f), W = S, D = S, H = S * b.v(.9f, .08f);
    if (b.detail == 2) {
        b.box(M::Wood, {0, H * .5f, 0}, {W * .5f, H * .5f, D * .5f}, 1);
    } else {
        b.dye = {.6f, .58f, .56f};
        b.box(M::Wood, {0, H * .5f, 0}, {W * .5f - .015f, H * .5f - .015f, D * .5f - .015f}, 1);
        b.dye = {1, 1, 1};
        for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
            b.box(M::Wood, {sx * (W * .5f - .02f), H * .5f, sz * (D * .5f - .02f)}, {.02f, H * .5f, .02f}, 2);
        for (float y : {.02f, H - .02f}) for (float s : {-1.f, 1.f}) {
            b.box(M::Wood, {0, y, s * (D * .5f - .02f)}, {W * .5f - .04f, .02f, .02f}, 3);
            b.box(M::Wood, {s * (W * .5f - .02f), y, 0}, {.02f, .02f, D * .5f - .04f}, 4);
        }
    }
    if (b.fine()) {
        const float ph = (H - .08f) / 3.f, pd = (D - .08f) / 3.f;
        for (int i = 0; i < 3; ++i) for (float s : {-1.f, 1.f}) {
            const float y = .04f + ph * (i + .5f);
            b.box(M::Wood, {0, y, s * (D * .5f - .012f)}, {W * .5f - .04f, ph * .5f - .004f, .008f}, 10 + i);
            b.box(M::Wood, {s * (W * .5f - .012f), y, 0}, {.008f, ph * .5f - .004f, D * .5f - .04f}, 13 + i);
            if (i != 1 || s < 0)
                b.box(M::Wood, {0, H - .012f, -D * .5f + .04f + pd * (i + .5f)}, {W * .5f - .04f, .008f, pd * .5f - .004f}, 16 + i);
        }
        for (float s : {-1.f, 1.f}) {
            b.beam(M::Wood, {-W * .5f + .04f, .04f, s * (D * .5f - .006f)}, {W * .5f - .04f, H - .04f, s * (D * .5f - .006f)},
                   .006f, .03f, 20, {0, 0, 1});
            // Rope handles through the side boards.
            std::vector<Vec3> rope;
            for (int i = 0; i <= 10; ++i) {
                const float a = kPi * i / 10.f;
                rope.push_back({s * (W * .5f + .008f + .025f * dm::sin(a)), H * .62f - .05f * dm::sin(a) * .4f, -.08f + .16f * i / 10.f});
            }
            b.tube(M::Rope, rope, {.009f}, 6, 21);
            for (float z : {-.08f, .08f}) b.stud(M::Rope, {s * (W * .5f + .004f), H * .62f, z}, {s, 0, 0}, .014f, 21);
        }
        // Nail heads at the batten crossings, straw spilling from the open board.
        for (float sx : {-1.f, 1.f}) for (float y : {.02f, H - .02f})
            for (float sz : {-1.f, 1.f}) b.stud(M::Iron, {sx * (W * .5f - .02f), y, sz * D * .5f}, {0, 0, sz}, .006f, 22);
        for (int k = 0; k < 14; ++k) {
            const float x = ((k + .5f) / 14.f - .5f) * (W - .14f) + .02f * b.jit(500 + k, 1);
            const float a = kTwoPi * k * .382f + 1.5f * b.jit(500 + k, 2);
            const float tilt = .55f + .25f * b.jit(500 + k, 3);
            b.beam(M::Straw, {x, H - .03f, -D * .5f + .04f + pd * 1.5f}, {x + .05f * dm::cos(a), H + .04f * tilt + .01f, -D * .5f + .04f + pd * 1.5f + .05f * dm::sin(a)},
                   .002f, .002f, 23);
        }
    }
    b.socket("top", {0, H, 0}, {0, 1, 0});
}

void bucket(Builder& b) {
    const float H = b.v(.32f, .08f), rb = b.v(.13f, .08f), rt = rb * 1.22f;
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    const std::vector<Vec2> wall{{rb, 0}, {rt, H}, {rt - .012f, H}, {rb - .012f, .025f}};
    if (b.fine()) {
        const int staves = 14;
        for (int k = 0; k < staves; ++k) {
            Builder::LatheOpts s; s.a0 = kTwoPi * k / staves + .006f; s.a1 = kTwoPi * (k + 1) / staves - .006f;
            s.scale = 1.f + .006f * b.jit(600 + k);
            b.lathe(M::Wood, at({}), wall, 3, 1 + k, s);
        }
        b.dye = {.35f, .3f, .27f};
        Builder::LatheOpts in; in.capStart = in.capEnd = true; in.scale = .985f;
        b.lathe(M::Wood, at({}), wall, 14, 0, in);
        b.dye = {.55f, .65f, .72f}; // a little water
        Builder::LatheOpts water; water.capEnd = true;
        b.lathe(M::Wood, at({}), {{rb - .012f + (rt - rb) * .55f, H * .55f}, {rb - .016f + (rt - rb) * .55f, H * .55f}}, 14, 0, water);
        b.dye = {1, 1, 1};
    } else {
        b.lathe(M::Wood, at({}), wall, b.rs(), 1, o);
    }
    std::vector<float> hoops = b.mid() ? std::vector<float>{.045f, H - .06f} : std::vector<float>{H - .06f};
    for (float y : hoops) {
        const float rr = rb + (rt - rb) * (y + .015f) / H + .001f;
        b.lathe(M::Iron, at({}), {{rr - .003f, y - .015f}, {rr + .004f, y - .012f}, {rr + .004f, y + .012f}, {rr, y + .015f}}, b.rs(), 2);
    }
    if (b.fine()) {
        // Bail with a turned wooden grip, riveted ears.
        std::vector<Vec3> bail;
        for (int i = 0; i <= 16; ++i) {
            const float a = kPi * i / 16.f;
            bail.push_back({(rt + .014f) * dm::cos(a), H - .035f + (rt + .014f) * .9f * dm::sin(a), 0});
        }
        b.tube(M::Iron, bail, {.005f}, 6, 3);
        b.turned(M::Wood, {-.05f, H - .035f + (rt + .014f) * .9f, 0}, {.05f, H - .035f + (rt + .014f) * .9f, 0},
                 {{0, .011f}, {.2f, .014f}, {.8f, .014f}, {1, .011f}}, 8, 5);
        for (float s : {-1.f, 1.f}) {
            b.box(M::Iron, {s * (rt + .002f), H - .045f, 0}, {.006f, .03f, .014f}, 4);
            b.stud(M::Iron, {s * (rt + .008f), H - .06f, 0}, {s, 0, 0}, .005f, 4);
        }
    } else if (b.mid()) {
        b.torus(M::Iron, rotX({0, H - .03f, 0}, kPi * .5f), rt + .012f, .005f, b.rs(), 5, 3, kPi, kTwoPi);
    }
    b.cylindrical = true;
    b.socket("handle", {0, H + rt - .02f, 0}, {0, 1, 0});
    b.socket("fill", {0, H - .02f, 0}, {0, 1, 0});
}

void sack(Builder& b) {
    const float H = b.v(.62f, .1f), R = b.v(.22f, .1f);
    std::vector<Vec2> body = b.detail == 2
        ? std::vector<Vec2>{{R * .82f, 0}, {R, H * .3f}, {R * .7f, H * .8f}, {R * .2f, H * .93f}}
        : b.fine() ? std::vector<Vec2>{{R * .8f, 0}, {R * .93f, .025f}, {R * .99f, .07f}, {R, H * .2f}, {R * 1.01f, H * .35f},
                                       {R * .97f, H * .5f}, {R * .9f, H * .63f}, {R * .76f, H * .74f}, {R * .55f, H * .83f},
                                       {R * .32f, H * .89f}, {R * .2f, H * .93f}}
                   : std::vector<Vec2>{{R * .82f, 0}, {R * .98f, .07f}, {R, H * .3f}, {R * .95f, H * .6f},
                                       {R * .7f, H * .8f}, {R * .3f, H * .9f}, {R * .2f, H * .93f}};
    b.dye = {.82f, .72f, .52f}; // undyed burlap
    Builder::LatheOpts o; o.capStart = true; o.wobble = .07f; o.folds = b.fine() ? .035f : 0.f;
    b.lathe(M::Cloth, at({}), body, b.fine() ? b.rs() * 2 : b.rs(), 1, o);
    Builder::LatheOpts tuft; tuft.capEnd = true; tuft.wobble = .15f; tuft.folds = b.fine() ? .12f : 0.f;
    b.lathe(M::Cloth, at({}), {{R * .2f, H * .93f}, {R * .36f, H * .97f}, {R * .4f, H * .99f}, {R * .26f, H}}, b.fine() ? b.rs() * 2 : b.rs(2), 2, tuft);
    if (b.fine()) {
        // Sewn-on patch (same surface, slightly raised) in a darker cloth.
        b.dye = {.6f, .5f, .38f};
        Builder::LatheOpts patch = o; patch.a0 = .3f; patch.a1 = 1.1f; patch.scale = 1.012f; patch.capStart = false;
        b.lathe(M::Cloth, at({}), {{R, H * .2f}, {R * 1.01f, H * .35f}, {R * .97f, H * .5f}}, 8, 1, patch);
    }
    b.dye = {1, 1, 1};
    if (b.fine()) {
        // Wrapped rope tie with two hanging ends.
        for (int k = 0; k < 3; ++k) b.torus(M::Rope, at({0, H * .915f + k * .011f, 0}), R * .23f, .007f, b.rs(), 5, 3);
        for (float s : {-1.f, 1.f}) {
            std::vector<Vec3> end;
            for (int i = 0; i <= 6; ++i) {
                const float t = i / 6.f;
                end.push_back({s * (R * .25f + .05f * t), H * .925f - .12f * t * t, R * .2f + .02f * t});
            }
            b.tube(M::Rope, end, {.007f}, 5, 4);
        }
    } else if (b.mid()) {
        b.torus(M::Rope, at({0, H * .925f, 0}), R * .22f, .012f, b.rs(), 5, 3);
    }
    b.cylindrical = true;
    b.socket("grab", {0, H * .92f, 0}, {0, 1, 0});
}

// ---------------------------------------------------------------- lighting
void candle(Builder& b, Vec3 base, float h, float r, unsigned salt) {
    if (b.fine()) {
        // Slightly irregular, melted top with a crater and drips.
        b.turned(M::Wax, base, base + Vec3{0, h, 0}, {{0, r}, {.7f, r * .98f}, {.95f, r * 1.02f}, {.98f, r * .9f}, {1, r * .55f}}, b.rs(2), salt);
        for (int k = 0; k < 3; ++k) {
            const float a = kTwoPi * b.hashUnit(salt + k, 7);
            const Vec3 d{dm::cos(a), 0, dm::sin(a)};
            const float len = h * (.15f + .35f * b.hashUnit(salt + k, 8));
            b.tube(M::Wax, {base + d * (r * .98f) + Vec3{0, h * .98f, 0}, base + d * (r * 1.04f) + Vec3{0, h * .98f - len * .5f, 0},
                            base + d * (r * 1.02f) + Vec3{0, h * .98f - len, 0}}, {r * .22f, r * .2f, r * .14f}, 5, salt + 1);
        }
        b.dye = {.15f, .12f, .1f};
        b.cyl(M::Rope, base + Vec3{0, h * .98f, 0}, base + Vec3{0, h + .012f, 0}, .0015f, .001f, 4, 0);
        b.dye = {1, 1, 1};
    } else {
        b.cyl(M::Wax, base, base + Vec3{0, h, 0}, r, r * .96f, b.rs(2), salt);
    }
    b.flame(base + Vec3{0, h + .004f, 0}, .045f);
}

void candlestick(Builder& b) {
    const float Hs = b.v(.22f, .12f), Hc = b.v(.16f, .2f);
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    std::vector<Vec2> path = b.detail == 2
        ? std::vector<Vec2>{{.08f, 0}, {.05f, .02f}, {.015f, .04f}, {.014f, Hs - .02f}, {.05f, Hs - .01f}, {.05f, Hs}}
        : b.fine() ? std::vector<Vec2>{{.08f, .008f}, {.085f, .012f}, {.083f, .018f}, {.06f, .024f}, {.04f, .034f}, {.03f, .05f},
                                       {.017f, .06f}, {.024f, .07f}, {.015f, .08f}, {.012f, Hs * .4f}, {.022f, Hs * .44f},
                                       {.03f, Hs * .5f}, {.022f, Hs * .56f}, {.013f, Hs * .6f}, {.012f, Hs * .8f}, {.019f, Hs * .84f},
                                       {.013f, Hs - .025f}, {.045f, Hs - .016f}, {.058f, Hs - .01f}, {.06f, Hs - .004f},
                                       {.054f, Hs}, {.03f, Hs + .002f}}
                   : std::vector<Vec2>{{.08f, 0}, {.08f, .01f}, {.05f, .02f}, {.016f, .04f}, {.014f, Hs * .45f},
                                       {.026f, Hs * .5f}, {.014f, Hs * .55f}, {.013f, Hs - .02f}, {.05f, Hs - .012f},
                                       {.052f, Hs}, {.03f, Hs + .004f}};
    b.lathe(M::Bronze, at({}), path, b.fine() ? b.rs() * 2 : b.rs(), 1, o);
    if (b.fine()) {
        // Three ball feet and a scalloped drip pan rim.
        for (int k = 0; k < 3; ++k) {
            const float a = kTwoPi * k / 3.f + kPi * .5f;
            b.turned(M::Bronze, {.065f * dm::cos(a), 0, .065f * dm::sin(a)}, {.065f * dm::cos(a), .012f, .065f * dm::sin(a)},
                     {{0, .004f}, {.3f, .009f}, {.7f, .009f}, {1, .006f}}, 8, 2);
        }
        for (int k = 0; k < 8; ++k) {
            const float a = kTwoPi * k / 8.f;
            b.stud(M::Bronze, {.058f * dm::cos(a), Hs - .006f, .058f * dm::sin(a)}, {dm::cos(a), .6f, dm::sin(a)}, .009f, 3);
        }
        // Thumb ring on the stem.
        b.torus(M::Bronze, rotZ({.045f, Hs * .5f, 0}, kPi * .5f), .02f, .004f, 12, 5, 4);
    }
    candle(b, {0, Hs, 0}, Hc, .018f, 10);
    b.light({0, Hs + Hc + .025f, 0}, .5f, 3.f);
    b.cylindrical = true;
    b.socket("light", {0, Hs + Hc + .025f, 0}, {0, 1, 0});
    b.socket("grip", {0, Hs * .5f, 0}, {0, 1, 0});
}

void lantern(Builder& b) {
    const float S = b.v(.13f, .08f), H = b.v(.34f, .08f), h = H - .1f, yc = .02f + h * .5f;
    const float fy = b.fine() ? .012f : 0.f; // raised on ball feet at LOD 0
    b.box(M::Iron, {0, .01f + fy, 0}, {S, .01f, S}, 1);
    if (b.fine()) for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
        b.turned(M::Iron, {sx * (S - .015f), 0, sz * (S - .015f)}, {sx * (S - .015f), fy, sz * (S - .015f)}, {{0, .005f}, {.5f, .011f}, {1, .006f}}, 8, 1);
    for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
        b.box(M::Iron, {sx * (S - .008f), yc + fy, sz * (S - .008f)}, {.008f, h * .5f, .008f}, 2);
    for (float s : {-1.f, 1.f}) {
        b.box(M::Horn, {0, yc + fy, s * (S - .008f)}, {S - .016f, h * .5f, .003f}, 3);
        b.box(M::Horn, {s * (S - .008f), yc + fy, 0}, {.003f, h * .5f, S - .016f}, 3);
        if (b.fine()) {
            // Diamond lattice over the horn panes.
            for (float d : {-1.f, 1.f}) {
                b.beam(M::Iron, {-(S - .016f), yc + fy - d * h * .45f, s * (S - .004f)}, {S - .016f, yc + fy + d * h * .45f, s * (S - .004f)}, .002f, .0025f, 4, {0, 0, 1});
                b.beam(M::Iron, {s * (S - .004f), yc + fy - d * h * .45f, -(S - .016f)}, {s * (S - .004f), yc + fy + d * h * .45f, S - .016f}, .002f, .0025f, 4, {1, 0, 0});
            }
            b.box(M::Iron, {0, yc + fy, s * (S - .004f)}, {S - .016f, .006f, .002f}, 4);
            b.box(M::Iron, {s * (S - .004f), yc + fy, 0}, {.002f, .006f, S - .016f}, 4);
            b.box(M::Iron, {0, .02f + fy + h - .006f, s * (S - .004f)}, {S - .008f, .006f, .003f}, 4);
            b.box(M::Iron, {s * (S - .004f), .02f + fy + h - .006f, 0}, {.003f, .006f, S - .008f}, 4);
        }
    }
    Builder::LatheOpts o; o.capStart = o.capEnd = true; o.a0 = kPi * .25f; o.a1 = kPi * 2.25f;
    b.lathe(M::Iron, at({0, fy, 0}), {{S * 1.414f + .01f, .02f + h}, {S * .4f, H - .02f}, {.015f, H}}, 4, 5, o);
    if (b.fine()) {
        // Vented chimney cap, finial and two hinged hanging rings.
        for (int k = 0; k < 8; ++k) {
            const float a = kTwoPi * k / 8.f;
            b.box(M::Iron, {.03f * dm::cos(a), H + fy + .012f, .03f * dm::sin(a)}, {.004f, .012f, .004f}, 6);
        }
        b.cyl(M::Iron, {0, H + fy, 0}, {0, H + fy + .006f, 0}, .04f, .04f, b.rs(2), 6);
        b.cyl(M::Iron, {0, H + fy + .024f, 0}, {0, H + fy + .03f, 0}, .045f, .035f, b.rs(2), 6);
        b.turned(M::Iron, {0, H + fy + .03f, 0}, {0, H + fy + .055f, 0}, {{0, .006f}, {.5f, .012f}, {1, .002f}}, 8, 6);
        b.cyl(M::Iron, {S - .01f, yc + fy - h * .3f, S}, {S - .01f, yc + fy + h * .3f, S}, .004f, .004f, 6, 2);
    }
    if (b.mid()) b.torus(M::Iron, rotX({0, H + fy + .075f, 0}, kPi * .5f), .03f, .005f, b.rs(), 5, 7);
    candle(b, {0, .02f + fy, 0}, .1f, .015f, 8);
    b.light({0, .15f + fy, 0}, .7f, 4.f);
    b.socket("hang", {0, H + fy + .1f, 0}, {0, 1, 0});
    b.socket("light", {0, .15f + fy, 0}, {0, 1, 0});
}

void wallTorch(Builder& b) {
    const float len = b.v(.5f, .1f);
    if (b.fine()) {
        // Shaped backplate (pointed ends) with nails.
        b.prism(M::Iron, at({0, 0, .005f}), {{0, 0}, {.04f, .04f}, {.045f, .2f}, {0, .24f}, {-.045f, .2f}, {-.04f, .04f}}, .005f, 1);
        for (float y : {.025f, .215f}) b.stud(M::Iron, {0, y, .01f}, {0, 0, 1}, .008f, 2);
        // Scrolled bracket under the arm.
        auto curl = Builder::spiral({0, .1f, .07f}, {0, 0, -1}, {0, -1, 0}, .045f, .01f, -kPi * .4f, kTwoPi * .8f, 18);
        b.tube(M::Iron, curl, {.005f}, 5, 3);
    } else {
        b.box(M::Iron, {0, .12f, .006f}, {.035f, .12f, .006f}, 1);
    }
    b.beam(M::Iron, {0, .07f, .012f}, {0, .18f, .125f}, .008f, .008f, 3);
    const Vec3 ring{0, .18f, .15f}, d = fuhgl::math::normalize(Vec3{0, 1, .18f});
    b.torus(M::Iron, at(ring), .03f, .006f, b.rs(), 5, 4);
    if (b.fine()) b.torus(M::Iron, at(ring - d * .1f), .026f, .004f, b.rs(), 4, 4);
    const Vec3 bottom = ring - d * (len * .32f), top = ring + d * (len * .68f);
    b.cyl(M::Wood, bottom, top, .016f, .021f, b.rs(2), 5);
    b.dye = {.45f, .38f, .30f};
    if (b.fine()) {
        // Pitch-soaked wrapping: cloth core with a helical rope binding.
        b.dye = {.32f, .27f, .22f};
        b.turned(M::Cloth, top - d * .11f, top + d * .025f, {{0, .024f}, {.3f, .033f}, {.7f, .035f}, {1, .026f}}, b.rs(), 6);
        b.dye = {.45f, .38f, .30f};
        const Vec3 side = fuhgl::math::normalize(fuhgl::math::cross(d, Vec3{1, 0, 0})), side2 = fuhgl::math::cross(d, side);
        std::vector<Vec3> helix;
        for (int i = 0; i <= 40; ++i) {
            const float t = i / 40.f, a = kTwoPi * 4.f * t;
            helix.push_back(top - d * (.1f - .11f * t) + (side * dm::cos(a) + side2 * dm::sin(a)) * .035f);
        }
        b.tube(M::Rope, helix, {.004f}, 4, 7);
    } else {
        b.cyl(M::Rope, top - d * .1f, top + d * .02f, .03f, .032f, b.rs(), 6);
    }
    b.dye = {1, 1, 1};
    b.flame(top + d * .02f, .2f, d);
    b.light(top + d * .1f, 1.2f, 6.f);
    b.socket("mount", {0, .12f, 0}, {0, 0, -1});
    b.socket("light", top + d * .1f, {0, 1, 0});
    b.socket("grab", ring - d * .1f, d);
}

void brazier(Builder& b) {
    const float Hb = b.v(.7f, .08f), R = b.v(.32f, .1f);
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    b.lathe(M::Iron, at({}), {{R * .35f, Hb - .16f}, {R * .75f, Hb - .11f}, {R, Hb}, {R + .015f, Hb},
                              {R + .015f, Hb + .012f}, {R - .008f, Hb + .012f}, {R * .72f, Hb - .1f},
                              {R * .33f, Hb - .145f}}, b.fine() ? b.rs() * 2 : b.rs(), 1, o);
    Vec3 foot[3], top[3];
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        top[k] = d * (R * .62f) + Vec3{0, Hb - .12f, 0};
        foot[k] = d * (R * 1.05f) + Vec3{0, .03f, 0};
        if (b.fine()) {
            // Bowed leg ending in an outward scroll foot.
            std::vector<Vec3> leg;
            for (int i = 0; i <= 10; ++i) {
                const float t = i / 10.f;
                leg.push_back(lerp(top[k], foot[k] + Vec3{0, .03f, 0}, t) + d * (.05f * dm::sin(kPi * t)));
            }
            b.tube(M::Iron, leg, {.015f}, 6, 2);
            b.box(M::Iron, foot[k] + d * .03f - Vec3{0, .028f, 0}, {.014f, .002f, .014f}, 3);
            auto curl = Builder::spiral(foot[k] + d * .03f + Vec3{0, .0118f, 0}, d * -1.f, {0, 1, 0}, .03f, .008f, -kPi * .5f, kTwoPi * .75f, 14);
            curl.insert(curl.begin(), foot[k] + Vec3{0, .03f, 0});
            b.tube(M::Iron, curl, {.009f}, 6, 3);
            // Ring handles riveted under the rim.
            const Vec3 hd{dm::cos(a + kPi / 3.f), 0, dm::sin(a + kPi / 3.f)};
            b.stud(M::Iron, hd * (R * .95f) + Vec3{0, Hb - .03f, 0}, hd, .012f, 4);
            Frame ring; ring.o = hd * (R + .03f) + Vec3{0, Hb - .06f, 0}; ring.x = hd; ring.z = {0, 1, 0}; ring.y = fuhgl::math::cross(ring.z, ring.x);
            b.torus(M::Iron, ring, .03f, .005f, 12, 4, 4);
        } else {
            b.cyl(M::Iron, foot[k], top[k], .014f, .016f, b.rs(2), 2);
            if (b.mid()) b.box(M::Iron, foot[k] - Vec3{0, .01f, 0}, {.035f, .01f, .035f}, 3);
        }
    }
    if (b.fine()) for (int k = 0; k < 12; ++k) {
        const float a = kTwoPi * k / 12.f;
        b.stud(M::Iron, {(R + .015f) * dm::cos(a), Hb + .012f, (R + .015f) * dm::sin(a)}, {0, 1, 0}, .006f, 5);
    }
    if (b.mid()) {
        const float f = .2f / (Hb - .14f), rr = R * (1.05f + (.62f - 1.05f) * f) + (b.fine() ? .04f : 0.f);
        b.torus(M::Iron, at({0, .02f + (Hb - .14f) * f + (b.fine() ? .02f : 0.f), 0}), rr, .007f, b.rs(), 4, 4);
        const int coals = b.fine() ? 26 : 6;
        for (int i = 0; i < coals; ++i) {
            const float a = kTwoPi * b.hashUnit(100 + i, 1), rad = R * .62f * std::sqrt(b.hashUnit(100 + i, 2));
            const float s = .03f + .03f * b.hashUnit(100 + i, 3);
            const bool glowing = b.p.lit && b.hashUnit(100 + i, 5) < .35f;
            b.dye = glowing ? Vec3{3.2f, 1.2f, .5f} : Vec3{.22f, .2f, .19f};
            b.obox(M::Stone, rotY({rad * dm::cos(a), Hb - .1f + .04f * b.hashUnit(100 + i, 4) * (1.f - rad / R), rad * dm::sin(a)}, a),
                   {s, s * .7f, s * .8f}, 100 + i);
        }
        b.dye = {1, 1, 1};
        for (int i = 0; i < (b.fine() ? 5 : 3); ++i) {
            const float a = kTwoPi * i / (b.fine() ? 5.f : 3.f) + .4f;
            b.flame({R * .28f * dm::cos(a), Hb - .07f, R * .28f * dm::sin(a)}, .2f + .08f * b.p.variation * b.hashUnit(200 + i, 1));
        }
    } else {
        b.dye = {.22f, .2f, .19f};
        b.cyl(M::Stone, {0, Hb - .13f, 0}, {0, Hb - .05f, 0}, R * .55f, R * .72f, b.rs(), 100);
        b.dye = {1, 1, 1};
        b.flame({0, Hb - .06f, 0}, .3f);
    }
    b.light({0, Hb + .15f, 0}, 2.f, 7.f);
    b.cylindrical = true;
    b.socket("fuel", {0, Hb - .05f, 0}, {0, 1, 0});
    b.socket("light", {0, Hb + .15f, 0}, {0, 1, 0});
}

void chandelier(Builder& b) {
    const float R = b.v(.45f, .1f), Hc = b.v(1.f, .1f), y = .12f;
    b.torus(M::Wood, at({0, y, 0}), R, .035f, b.rs() * 2, b.mid() ? 6 : 4, 1);
    if (b.fine()) {
        // Iron bands around the wooden wheel, turned hub with a hanging pendant.
        for (int k = 0; k < 6; ++k) {
            const float a = kTwoPi * k / 6.f + kPi / 6.f;
            Frame band; band.o = Vec3{dm::cos(a), 0, dm::sin(a)} * R + Vec3{0, y, 0};
            band.x = {dm::cos(a), 0, dm::sin(a)}; band.z = {0, 1, 0};
            band.y = fuhgl::math::cross(band.z, band.x);
            b.torus(M::Iron, band, .038f, .005f, 12, 4, 7);
        }
        b.turned(M::Wood, {0, 0, 0}, {0, y + .07f, 0}, {{0, .004f}, {.12f, .025f}, {.3f, .015f}, {.45f, .04f}, {.6f, .055f}, {.8f, .05f}, {.9f, .03f}, {1, .02f}}, b.rs(), 2);
    } else {
        b.cyl(M::Wood, {0, y - .045f, 0}, {0, y + .045f, 0}, .05f, .05f, b.rs(), 2);
    }
    const int chains = 4;
    for (int k = 0; k < chains; ++k) {
        const float a = kTwoPi * k / chains + kPi * .25f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        if (b.mid()) b.beam(M::Wood, d * .04f + Vec3{0, y, 0}, d * (R - .02f) + Vec3{0, y, 0}, .018f, .018f, 3, {0, 1, 0});
        if (b.fine()) {
            // S-scroll decoration on top of each spoke.
            const Vec3 mid = d * (R * .55f) + Vec3{0, y + .02f, 0};
            auto s1 = Builder::spiral(mid - d * .045f + Vec3{0, .03f, 0}, d, {0, 1, 0}, .03f, .008f, -kPi * .5f, kPi * 1.3f, 12);
            auto s2 = Builder::spiral(mid + d * .045f + Vec3{0, .03f, 0}, d * -1.f, {0, 1, 0}, .03f, .008f, -kPi * .5f, kPi * 1.3f, 12);
            b.tube(M::Iron, s1, {.004f}, 4, 5);
            b.tube(M::Iron, s2, {.004f}, 4, 5);
        }
        const Vec3 from = d * R + Vec3{0, y + .03f, 0}, to{0, Hc, 0};
        if (b.fine()) {
            const float len = fuhgl::math::length(to - from);
            const int links = static_cast<int>(len / .045f);
            const Vec3 dir = (to - from) / len;
            for (int i = 0; i < links; ++i) {
                // Ring plane (frame xz) contains the chain direction and turns 90 degrees per link.
                const Frame f = along(from + dir * (.045f * (i + .5f)), dir, d);
                Frame link; link.o = f.o; link.x = f.y; link.z = (i % 2) ? f.x : f.z;
                link.y = fuhgl::math::cross(link.z, link.x);
                b.torus(M::Iron, link, .018f, .0035f, 6, 4, 4);
            }
        } else if (b.mid()) {
            b.cyl(M::Iron, from, to, .004f, .004f, 4, 4);
        } else {
            b.beam(M::Iron, from, to, .004f, .004f, 4);
        }
    }
    if (b.mid()) b.torus(M::Iron, rotX({0, Hc + .03f, 0}, kPi * .5f), .03f, .006f, b.rs(), 5, 5);
    for (int k = 0; k < 6; ++k) {
        const float a = kTwoPi * k / 6.f;
        const Vec3 c = Vec3{dm::cos(a), 0, dm::sin(a)} * R + Vec3{0, y + .035f, 0};
        if (b.fine()) {
            // Drip pan with a turned socket.
            Builder::LatheOpts pan; pan.capStart = pan.capEnd = true;
            b.lathe(M::Iron, at(c), {{.012f, 0}, {.04f, .006f}, {.045f, .012f}, {.04f, .012f}, {.02f, .008f}, {.02f, .028f}, {.024f, .03f}, {.019f, .032f}}, b.rs(), 6, pan);
            candle(b, c + Vec3{0, .03f, 0}, .12f, .016f, 10 + k * 2);
        } else {
            if (b.mid()) b.cyl(M::Iron, c, c + Vec3{0, .012f, 0}, .03f, .032f, b.rs(2), 6);
            candle(b, c + Vec3{0, b.mid() ? .012f : 0.f, 0}, .12f, .016f, 10 + k * 2);
        }
        char name[16];
        std::snprintf(name, sizeof name, "light_%d", k);
        b.socket(name, c + Vec3{0, .19f, 0}, {0, 1, 0});
    }
    b.light({0, y + .2f, 0}, 1.6f, 7.f);
    b.socket("hang", {0, Hc + .06f, 0}, {0, 1, 0});
}

void build(Builder& b, K kind) {
    switch (kind) {
    case K::TrestleTable: trestleTable(b); break;
    case K::Bench: bench(b); break;
    case K::Stool: stool(b); break;
    case K::Chair: chair(b); break;
    case K::Bed: bed(b); break;
    case K::Shelf: shelf(b); break;
    case K::PlankDoor: plankDoor(b); break;
    case K::ArchedDoor: archedDoor(b); break;
    case K::Trapdoor: trapdoor(b); break;
    case K::Portcullis: portcullis(b); break;
    case K::Hammer: hammer(b); break;
    case K::Axe: axe(b); break;
    case K::Pitchfork: pitchfork(b); break;
    case K::Shovel: shovel(b); break;
    case K::Anvil: anvil(b); break;
    case K::Barrel: barrel(b); break;
    case K::Chest: chest(b); break;
    case K::Crate: crate(b); break;
    case K::Bucket: bucket(b); break;
    case K::Sack: sack(b); break;
    case K::Candlestick: candlestick(b); break;
    case K::Lantern: lantern(b); break;
    case K::WallTorch: wallTorch(b); break;
    case K::Brazier: brazier(b); break;
    case K::Chandelier: chandelier(b); break;
    }
}

struct KindInfo { const char* name; MedievalPropFamily family; };
const KindInfo kKinds[kMedievalPropKindCount] = {
    {"trestle_table", MedievalPropFamily::Furniture}, {"bench", MedievalPropFamily::Furniture},
    {"stool", MedievalPropFamily::Furniture}, {"chair", MedievalPropFamily::Furniture},
    {"bed", MedievalPropFamily::Furniture}, {"shelf", MedievalPropFamily::Furniture},
    {"plank_door", MedievalPropFamily::Door}, {"arched_door", MedievalPropFamily::Door},
    {"trapdoor", MedievalPropFamily::Door}, {"portcullis", MedievalPropFamily::Door},
    {"hammer", MedievalPropFamily::Tool}, {"axe", MedievalPropFamily::Tool},
    {"pitchfork", MedievalPropFamily::Tool}, {"shovel", MedievalPropFamily::Tool},
    {"anvil", MedievalPropFamily::Tool},
    {"barrel", MedievalPropFamily::Container}, {"chest", MedievalPropFamily::Container},
    {"crate", MedievalPropFamily::Container}, {"bucket", MedievalPropFamily::Container},
    {"sack", MedievalPropFamily::Container},
    {"candlestick", MedievalPropFamily::Lighting}, {"lantern", MedievalPropFamily::Lighting},
    {"wall_torch", MedievalPropFamily::Lighting}, {"brazier", MedievalPropFamily::Lighting},
    {"chandelier", MedievalPropFamily::Lighting},
};
bool validKind(K kind) {
    const int i = static_cast<int>(kind);
    return i >= 0 && i < kMedievalPropKindCount;
}

struct Fnv {
    std::uint64_t h = 1469598103934665603ULL;
    void bytes(const void* data, std::size_t n) {
        const auto* c = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < n; ++i) { h ^= c[i]; h *= 1099511628211ULL; }
    }
    void f(float v) { const auto u = dm::bitsOf(v); bytes(&u, sizeof u); }
    void v3(Vec3 v) { f(v.x); f(v.y); f(v.z); }
    void u(std::uint32_t v) { bytes(&v, sizeof v); }
    void s(const std::string& str) { u(static_cast<std::uint32_t>(str.size())); bytes(str.data(), str.size()); }
};

void grow(AssetBounds& b, bool& first, Vec3 v) {
    if (first) { b = {v, v}; first = false; return; }
    b.minimum = {std::min(b.minimum.x, v.x), std::min(b.minimum.y, v.y), std::min(b.minimum.z, v.z)};
    b.maximum = {std::max(b.maximum.x, v.x), std::max(b.maximum.y, v.y), std::max(b.maximum.z, v.z)};
}
} // namespace

const char* medievalPropKindName(MedievalPropKind kind) {
    return validKind(kind) ? kKinds[static_cast<int>(kind)].name : nullptr;
}
bool medievalPropKindFromName(const char* name, MedievalPropKind& out) {
    if (!name) return false;
    for (int i = 0; i < kMedievalPropKindCount; ++i)
        if (std::strcmp(kKinds[i].name, name) == 0) { out = static_cast<MedievalPropKind>(i); return true; }
    return false;
}
const char* medievalPropFamilyName(MedievalPropFamily family) {
    switch (family) {
    case MedievalPropFamily::Furniture: return "furniture";
    case MedievalPropFamily::Door: return "door";
    case MedievalPropFamily::Tool: return "tool";
    case MedievalPropFamily::Container: return "container";
    case MedievalPropFamily::Lighting: return "lighting";
    }
    return nullptr;
}
MedievalPropFamily medievalPropFamilyOf(MedievalPropKind kind) {
    return validKind(kind) ? kKinds[static_cast<int>(kind)].family : MedievalPropFamily::Furniture;
}
const char* propMaterialName(PropMaterial material) {
    const int i = static_cast<int>(material);
    return i >= 0 && i < kPropMaterialCount ? kMaterials[i].name : nullptr;
}

bool generateMedievalProp(const MedievalPropParams& p, MedievalPropData& out, std::string* error) {
    const int tone = static_cast<int>(p.wood);
    if (!validKind(p.kind) || !inRange(p.scale, .25f, 4.f) || !inRange(p.variation, 0.f, 1.f) ||
        !inRange(p.wear, 0.f, 1.f) || tone < 0 || tone > 2 || p.radialSegments < 6 || p.radialSegments > 48 ||
        p.lodCount < 1 || p.lodCount > 3)
        return fail(error, "Invalid medieval prop parameters");

    std::vector<Builder> levels;
    levels.reserve(static_cast<std::size_t>(p.lodCount));
    for (int lod = 0; lod < p.lodCount; ++lod) {
        levels.emplace_back(p, lod);
        build(levels.back(), p.kind);
    }
    const Builder& top = levels.front();

    MedievalPropData d;
    d.kind = p.kind;
    d.family = medievalPropFamilyOf(p.kind);
    d.id = std::string("medieval/") + medievalPropFamilyName(d.family) + "/" + medievalPropKindName(p.kind);
    // Compact material slots: only materials any part uses at any LOD.
    std::array<int, kPropMaterialCount> slotOf{};
    slotOf.fill(-1);
    for (int m = 0; m < kPropMaterialCount; ++m) {
        bool used = false;
        for (const auto& level : levels) for (const auto& part : level.parts)
            used = used || !part.meshes[static_cast<std::size_t>(m)].indices.empty();
        if (!used) continue;
        slotOf[static_cast<std::size_t>(m)] = static_cast<int>(d.materials.size());
        d.materials.push_back(slotFor(p, static_cast<M>(m)));
    }
    const float s = p.scale;
    for (std::size_t pi = 0; pi < top.parts.size(); ++pi) {
        const auto& src = top.parts[pi];
        PropPart part;
        part.name = src.name; part.joint = src.joint; part.pivot = src.pivot * s; part.axis = src.axis;
        part.minLimit = src.joint == PropJoint::Slide ? src.lo * s : src.lo;
        part.maxLimit = src.joint == PropJoint::Slide ? src.hi * s : src.hi;
        for (const auto& level : levels) {
            if (level.parts.size() != top.parts.size()) return fail(error, "Internal LOD part mismatch");
            PropPartLod lod;
            lod.slots.resize(d.materials.size());
            for (int m = 0; m < kPropMaterialCount; ++m) {
                const int slot = slotOf[static_cast<std::size_t>(m)];
                if (slot < 0) continue;
                MeshData mesh = level.parts[pi].meshes[static_cast<std::size_t>(m)];
                for (std::size_t i = 0; i < mesh.vertices.size(); i += MeshData::kFloatsPerVertex)
                    for (std::size_t axis = 0; axis < 3; ++axis) mesh.vertices[i + axis] *= s;
                lod.slots[static_cast<std::size_t>(slot)] = std::move(mesh);
            }
            part.lods.push_back(std::move(lod));
        }
        d.parts.push_back(std::move(part));
    }
    static const float kFractions[3] = {.25f, .08f, 0.f};
    for (int lod = 0; lod < p.lodCount; ++lod) {
        PropLodInfo info;
        info.screenFraction = lod + 1 < p.lodCount ? kFractions[lod] : 0.f;
        for (const auto& part : d.parts) for (const auto& mesh : part.lods[static_cast<std::size_t>(lod)].slots)
            info.triangles += static_cast<unsigned>(mesh.indices.size() / 3);
        d.lods.push_back(info);
    }
    // Bounds (rest pose, LOD 0) and auto colliders for parts without explicit ones.
    bool first = true;
    for (const auto& part : d.parts) {
        bool partFirst = true;
        AssetBounds pb;
        for (const auto& mesh : part.lods.front().slots)
            for (std::size_t i = 0; i < mesh.vertices.size(); i += MeshData::kFloatsPerVertex) {
                const Vec3 v = Vec3{mesh.vertices[i], mesh.vertices[i + 1], mesh.vertices[i + 2]} + part.pivot;
                grow(d.bounds, first, v);
                grow(pb, partFirst, v);
            }
        const bool explicitCollider = std::any_of(top.colliders.begin(), top.colliders.end(),
                                                  [&](const PropCollider& c) { return c.part == part.name; });
        if (!explicitCollider && !partFirst) {
            PropCollider c;
            c.part = part.name;
            c.center = (pb.minimum + pb.maximum) * .5f;
            c.halfExtents = (pb.maximum - pb.minimum) * .5f;
            if (top.cylindrical && &part == &d.parts.front()) {
                c.shape = PropCollider::Shape::Cylinder;
                c.halfExtents.x = c.halfExtents.z = std::max(c.halfExtents.x, c.halfExtents.z);
            }
            d.colliders.push_back(c);
        }
    }
    for (auto c : top.colliders) {
        c.center = c.center * s; c.halfExtents = c.halfExtents * s;
        d.colliders.push_back(c);
    }
    for (auto socket : top.sockets) { socket.position = socket.position * s; d.sockets.push_back(socket); }
    for (auto light : top.lights) {
        light.position = light.position * s; light.radius *= s;
        d.lights.push_back(light);
    }

    Fnv h;
    h.u(kMedievalPropGeneratorVersion); h.s(d.id);
    for (const auto& slot : d.materials) { h.s(slot.name); h.v3(slot.baseColor); }
    for (const auto& part : d.parts) {
        h.s(part.name); h.u(static_cast<std::uint32_t>(part.joint)); h.v3(part.pivot); h.v3(part.axis);
        for (const auto& mesh : part.lods.front().slots) {
            for (float f : mesh.vertices) h.f(f);
            for (auto i : mesh.indices) h.u(i);
            h.u(0xFFFFFFFFU);
        }
    }
    for (const auto& socket : d.sockets) { h.s(socket.name); h.v3(socket.position); }
    d.contentHash = h.h;
    out = std::move(d);
    if (error) error->clear();
    return true;
}

bool bakeMedievalProp(const MedievalPropData& prop, int lod, MeshData& out, int slot) {
    if (lod < 0 || lod >= static_cast<int>(prop.lods.size())) return false;
    if (slot >= static_cast<int>(prop.materials.size())) return false;
    MeshData merged;
    for (const auto& part : prop.parts) {
        const auto& slots = part.lods[static_cast<std::size_t>(lod)].slots;
        for (std::size_t si = 0; si < slots.size(); ++si) {
            if (slot >= 0 && static_cast<int>(si) != slot) continue;
            const auto& mesh = slots[si];
            const auto offset = static_cast<unsigned>(merged.vertexCount());
            const std::size_t start = merged.vertices.size();
            merged.vertices.insert(merged.vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
            for (std::size_t i = start; i < merged.vertices.size(); i += MeshData::kFloatsPerVertex) {
                merged.vertices[i] += part.pivot.x;
                merged.vertices[i + 1] += part.pivot.y;
                merged.vertices[i + 2] += part.pivot.z;
            }
            for (auto index : mesh.indices) merged.indices.push_back(offset + index);
        }
    }
    out = std::move(merged);
    return true;
}

} // namespace fuhglgraphics::procedural
