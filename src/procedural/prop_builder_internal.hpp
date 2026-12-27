#pragma once
// Internal: shared geometry builder of the period prop generators (medieval,
// antique, modern). Every builder runs once per LOD with the same parameters;
// random dimensions are drawn unconditionally at the top of a builder so all LODs
// share one silhouette, and per-part color variation is hashed from (seed, salt).
#include "fuhglgraphics/procedural/prop_asset.hpp"
#include <fuhglgraphics/math/deterministic.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace fuhglgraphics::procedural::propgen {

/// Era-independent generator parameters (copied from the public params struct).
struct PropBuildParams {
    unsigned seed = 1;
    float scale = 1.f, variation = .5f, wear = .25f;
    WoodTone wood = WoodTone::Oak;
    int radialSegments = 16, lodCount = 3;
    bool lit = true;
};
template <class P> PropBuildParams buildParams(const P& p) {
    PropBuildParams b;
    b.seed = p.seed; b.scale = p.scale; b.variation = p.variation; b.wear = p.wear; b.wood = p.wood;
    b.radialSegments = p.radialSegments; b.lodCount = p.lodCount; b.lit = p.lit;
    return b;
}
/// Range check shared by every period (kind is checked by the caller).
bool validBuildParams(const PropBuildParams& p);

using fuhgl::math::Vec2;
using fuhgl::math::Vec3;
using fuhgl::math::lerp;
using fuhgl::render::MeshData;
namespace dm = fuhglgraphics::math::dmath;
using M = PropMaterial;

inline constexpr float kPi = dm::kPi;
inline constexpr float kTwoPi = dm::kTwoPi;

inline bool fail(std::string* error, const char* message) {
    if (error) *error = message;
    return false;
}
inline bool inRange(float v, float lo, float hi) { return std::isfinite(v) && v >= lo && v <= hi; }
inline Vec3 mul(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }

inline std::uint32_t hash32(std::uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}
inline float unit(std::uint32_t h) { return static_cast<float>(h >> 8) * (1.f / 16777216.f); }

// ---------------------------------------------------------------- frames
/// Right-handed orthonormal frame: world = o + x*p.x + y*p.y + z*p.z.
struct Frame {
    Vec3 o{}, x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    Vec3 point(Vec3 p) const { return o + x * p.x + y * p.y + z * p.z; }
    Vec3 dir(Vec3 d) const { return x * d.x + y * d.y + z * d.z; }
};
inline Frame at(Vec3 o) { Frame f; f.o = o; return f; }
inline Frame rotX(Vec3 o, float a) {
    const float c = dm::cos(a), s = dm::sin(a);
    return {o, {1, 0, 0}, {0, c, s}, {0, -s, c}};
}
inline Frame rotY(Vec3 o, float a) {
    const float c = dm::cos(a), s = dm::sin(a);
    return {o, {c, 0, -s}, {0, 1, 0}, {s, 0, c}};
}
inline Frame rotZ(Vec3 o, float a) {
    const float c = dm::cos(a), s = dm::sin(a);
    return {o, {c, s, 0}, {-s, c, 0}, {0, 0, 1}};
}
/// Frame whose y axis points along `dir`; x follows `side` projected off y.
inline Frame along(Vec3 o, Vec3 dir, Vec3 side = {1, 0, 0}) {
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
inline Poly clipX(const Poly& in, float lo, float hi) {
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
inline const MaterialInfo kMaterials[kPropMaterialCount] = {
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
    {"marble", {.86f, .84f, .79f}, 0.f, .32f},
    {"terracotta", {.68f, .37f, .22f}, 0.f, .85f},
    {"gold", {.93f, .72f, .33f}, 1.f, .28f},
    {"glass", {.72f, .82f, .84f}, 0.f, .06f},
    {"steel", {.60f, .61f, .63f}, .9f, .35f},
    {"aluminum", {.80f, .81f, .83f}, .9f, .3f},
    {"plastic", {.78f, .78f, .77f}, 0.f, .45f},
    {"rubber", {.09f, .09f, .10f}, 0.f, .9f},
    {"ceramic", {.92f, .91f, .88f}, 0.f, .22f},
    {"cardboard", {.64f, .49f, .32f}, 0.f, .95f},
    {"lamp", {1.f, .96f, .86f}, 0.f, .5f},
};
inline Vec3 woodColor(WoodTone tone) {
    switch (tone) {
    case WoodTone::Pine: return {.58f, .45f, .31f};
    case WoodTone::Walnut: return {.27f, .19f, .13f};
    default: return kMaterials[0].color;
    }
}
inline Vec3 baseColor(const PropBuildParams& p, M m) {
    return m == M::Wood ? woodColor(p.wood) : kMaterials[static_cast<int>(m)].color;
}
inline Vec3 weathered(Vec3 c, M m, float w) {
    const float g = (c.x + c.y + c.z) / 3.f;
    switch (m) {
    case M::Iron: return lerp(c, {.36f, .20f, .11f}, .5f * w);
    case M::Bronze: return lerp(c, {.30f, .46f, .38f}, .35f * w);
    case M::Stone: return lerp(c, {.38f, .40f, .32f}, .25f * w) * (1.f - .1f * w);
    case M::Wax: return lerp(c, {.82f, .72f, .50f}, .4f * w);
    case M::Flame: case M::Lamp: case M::Gold: return c;
    case M::Steel: return lerp(c, {.42f, .26f, .16f}, .35f * w);
    case M::Aluminum: case M::Glass: case M::Ceramic: return lerp(c, {.62f, .60f, .55f}, .3f * w);
    case M::Plastic: return lerp(c, Vec3{g, g, g}, .3f * w) * (1.f - .15f * w);
    case M::Marble: return lerp(c, {.72f, .69f, .60f}, .35f * w);
    case M::Rubber: return c;
    case M::Horn: return c * (1.f - .2f * w);
    default: return lerp(c, Vec3{g, g, g} * .9f, .45f * w) * (1.f - .35f * w);
    }
}
inline PropMaterialSlot slotFor(const PropBuildParams& p, M m) {
    const auto& info = kMaterials[static_cast<int>(m)];
    PropMaterialSlot s;
    s.material = m; s.name = info.name;
    s.baseColor = weathered(baseColor(p, m), m, p.wear);
    s.metallic = info.metallic;
    s.roughness = std::min(1.f, info.roughness + (m == M::Iron || m == M::Steel ? .3f * p.wear : .05f * p.wear));
    if (m == M::Flame) s.emissive = {3.f, 1.6f, .5f};
    if (m == M::Lamp && p.lit) s.emissive = {2.6f, 2.4f, 2.f};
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
    Builder(const PropBuildParams& params, int detailLevel) : p(params), detail(detailLevel) {
        rng = 0x9E3779B97F4A7C15ULL ^ (static_cast<std::uint64_t>(p.seed) * 0xBF58476D1CE4E5B9ULL);
        grainPhase = kTwoPi * hashUnit(0, 99);
        part("body");
    }
    PropBuildParams p;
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
    /// Like `hashUnit`, for picks that change the shape: without variation every seed picks the same.
    float choice(unsigned salt, unsigned channel = 0) const {
        return p.variation > 0.f ? hashUnit(salt, channel) : unit(hash32(hash32(salt * 0x85EBCA6BU + channel)));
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
        static const float amp[kPropMaterialCount] = {.3f, .06f, .05f, .16f, .10f, .08f, .05f, .12f, .06f, .10f, 0.f,
                                                     .06f, .12f, .03f, 0.f, .03f, .02f, .02f, .03f, .02f, .10f, 0.f};
        const float a = amp[static_cast<int>(m)];
        const Vec3 c = baseColor(p, m) * (1.f - .5f * a + a * hashUnit(salt, static_cast<unsigned>(m)));
        return mul(weathered(c, m, p.wear), m == M::Flame ? Vec3{1, 1, 1} : dye);
    }
    /// Baked per-vertex shading: material grain/mottling plus contact darkening near the floor.
    Vec3 shade(Vec3 c, M m, Vec3 q) const {
        if (m == M::Flame || m == M::Lamp) return c;
        static const float amp[kPropMaterialCount] = {.10f, .07f, .05f, .08f, .05f, .07f, .02f, .09f, .03f, .06f, 0.f,
                                                      .07f, .06f, .03f, .02f, .03f, .02f, .01f, .02f, .01f, .05f, 0.f};
        static const float freq[kPropMaterialCount] = {31.f, 47.f, 41.f, 13.f, 23.f, 29.f, 11.f, 61.f, 17.f, 53.f, 1.f,
                                                       7.f, 19.f, 37.f, 5.f, 43.f, 53.f, 13.f, 29.f, 9.f, 71.f, 1.f};
        const int i = static_cast<int>(m);
        const float f = freq[i], ph = grainPhase;
        float g = dm::sin(q.x * f + dm::sin(q.z * f * .37f + ph) * 1.7f + ph) * dm::sin(q.y * f * .73f + q.z * f * .91f + 1.3f);
        if (m == M::Wood) g = .6f * g + .4f * dm::sin((q.x + q.z) * 160.f + dm::sin(q.y * 9.f + ph) * 3.f);
        if (m == M::Marble) g = 1.f - 2.f * std::pow(std::fabs(dm::sin((q.x + q.y * .6f + q.z * .8f) * 11.f + g * 2.5f + ph)), .25f);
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
inline Vec3 grounded(Vec3 foot, Vec3 top, float r) {
    const Vec3 d = top - foot;
    const float len = fuhgl::math::length(d);
    return foot + Vec3{0, r * std::sqrt(d.x * d.x + d.z * d.z) / len, 0};
}
/// Turned-leg profile (t, radius scale) with beads and a taper; plain at LOD >= 1.
inline std::vector<Vec2> legProfile(const Builder& b, float r) {
    if (!b.fine()) return {{0, r * .85f}, {1, r}};
    return {{0, r * .8f}, {.05f, r * .9f}, {.3f, r * .75f}, {.36f, r * 1.15f}, {.4f, r * .8f}, {.62f, r * .95f},
            {.66f, r * 1.2f}, {.7f, r * .9f}, {.93f, r}, {1, r * 1.05f}};
}
/// Iron strap with a curled (spiral) end lying on a z-facing surface.
inline void strapCurl(Builder& b, Vec3 end, float dirX, float zFace, float r) {
    if (!b.fine()) return;
    auto pts = Builder::spiral(end + Vec3{dirX * .035f, 0, 0}, {-dirX, 0, 0}, {0, 1, 0}, .035f, .008f, 0.f, kTwoPi * .9f, 14);
    for (auto& q : pts) q.z = zFace;
    b.tube(M::Iron, pts, {r}, 5, 90);
    auto down = Builder::spiral(end + Vec3{dirX * .035f, 0, 0}, {-dirX, 0, 0}, {0, -1, 0}, .035f, .008f, 0.f, kTwoPi * .9f, 14);
    for (auto& q : down) q.z = zFace;
    b.tube(M::Iron, down, {r}, 5, 91);
}

/// Assembles the per-LOD builders into `out` (materials, parts, LOD info, bounds,
/// auto colliders, sockets, lights, content hash). `out.id`, `era`, `family` and
/// `generatorVersion` must be set by the caller.
bool assembleProp(const PropBuildParams& p, const std::vector<Builder>& levels, PropAsset& out, std::string* error);

/// Builds every LOD with `build(builder)` and assembles them.
template <class Fn>
bool generateWith(const PropBuildParams& p, PropAsset& out, std::string* error, Fn&& build) {
    std::vector<Builder> levels;
    levels.reserve(static_cast<std::size_t>(p.lodCount));
    for (int lod = 0; lod < p.lodCount; ++lod) {
        levels.emplace_back(p, lod);
        build(levels.back());
    }
    return assembleProp(p, levels, out, error);
}

} // namespace fuhglgraphics::procedural::propgen
