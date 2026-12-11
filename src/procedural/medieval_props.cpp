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
        part("body");
    }
    const MedievalPropParams& p;
    int detail;                       ///< 0 full, 1 reduced, 2 proxy
    Vec3 dye{1, 1, 1};                ///< multiplies the next parts' colors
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
    MeshData& mesh(M m) { return parts[static_cast<std::size_t>(current)].meshes[static_cast<std::size_t>(m)]; }
    unsigned emit(MeshData& mesh, Vec3 pos, Vec3 n, Vec3 c, float uu, float vv) {
        const Vec3 q = pos - parts[static_cast<std::size_t>(current)].pivot;
        const auto id = static_cast<unsigned>(mesh.vertexCount());
        mesh.vertices.insert(mesh.vertices.end(), {q.x, q.y, q.z, n.x, n.y, n.z, c.x, c.y, c.z, uu, vv});
        return id;
    }

    // --- primitives (positions are prop space, rest pose) ---
    void obox(M m, const Frame& f, Vec3 half, unsigned salt = 0) {
        auto data = fuhgl::render::shapes::boxData(half, color(m, salt));
        auto& out = mesh(m);
        const auto offset = static_cast<unsigned>(out.vertexCount());
        for (std::size_t i = 0; i < data.vertices.size(); i += MeshData::kFloatsPerVertex) {
            float* v = &data.vertices[i];
            const Vec3 q = f.point({v[0], v[1], v[2]}) - parts[static_cast<std::size_t>(current)].pivot;
            const Vec3 n = f.dir({v[3], v[4], v[5]});
            v[0] = q.x; v[1] = q.y; v[2] = q.z; v[3] = n.x; v[4] = n.y; v[5] = n.z;
        }
        out.vertices.insert(out.vertices.end(), data.vertices.begin(), data.vertices.end());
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
    };
    /// Surface of revolution around frame y; path is (radius, height). Each path
    /// segment's outward normal is (dy, -dr), so paths may turn inward (rims,
    /// open bowls). Optional flat caps at the first/last path point.
    void lathe(M m, const Frame& f, const std::vector<Vec2>& path, int segs, unsigned salt, LatheOpts o) {
        auto& out = mesh(m);
        const Vec3 col = color(m, salt);
        const float ph1 = kTwoPi * hashUnit(salt, 11), ph2 = kTwoPi * hashUnit(salt, 12);
        auto wob = [&](float a) {
            return 1.f + o.wobble * (.6f * dm::sin(2.f * a + ph1) + .4f * dm::sin(3.f * a + ph2));
        };
        auto ring = [&](float r, float y, float a) {
            const float w = wob(a);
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
                emit(out, ring(s0.x, s0.y, a), n, col, t, 0);
                emit(out, ring(s1.x, s1.y, a), n, col, t, 1);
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
            const auto center = emit(out, f.point({0, s.y, 0}), n, col, .5f, .5f);
            const auto base = static_cast<unsigned>(out.vertexCount());
            for (int i = 0; i < segs; ++i) {
                const float a = o.a0 + (o.a1 - o.a0) * static_cast<float>(i) / static_cast<float>(segs);
                emit(out, ring(s.x, s.y, a), n, col, .5f + .5f * dm::cos(a), .5f + .5f * dm::sin(a));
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
                emit(out, f.point(c + n * r), f.dir(n), col, static_cast<float>(i) / segMajor,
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
            for (const Vec2 q : poly) emit(out, f.point({q.x, q.y, z}), n, col, q.x, q.y);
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
            const auto A = emit(out, f.point({a.x, a.y, -hd}), n, col, 0, 0);
            const auto B = emit(out, f.point({b.x, b.y, -hd}), n, col, len, 0);
            const auto C = emit(out, f.point({b.x, b.y, hd}), n, col, len, 2 * hd);
            const auto D = emit(out, f.point({a.x, a.y, hd}), n, col, 0, 2 * hd);
            out.indices.insert(out.indices.end(), {A, B, C, A, C, D});
        }
    }
    /// Teardrop flame along `dir` from `base` (only when params.lit).
    void flame(Vec3 base, float size, Vec3 dir = {0, 1, 0}) {
        if (!p.lit) return;
        LatheOpts o; o.capStart = o.capEnd = true;
        lathe(M::Flame, along(base, dir), {{size * .35f, 0}, {size * .5f, size * .3f}, {size * .3f, size * .7f},
              {size * .03f, size}}, std::max(5, rs(2)), 0, o);
    }

private:
    std::uint64_t rng;
};

/// Raises a tilted round leg's foot so its bottom cap just touches y = 0.
Vec3 grounded(Vec3 foot, Vec3 top, float r) {
    const Vec3 d = top - foot;
    const float len = fuhgl::math::length(d);
    return foot + Vec3{0, r * std::sqrt(d.x * d.x + d.z * d.z) / len, 0};
}

// ---------------------------------------------------------------- furniture
void trestleTable(Builder& b) {
    const float L = b.v(1.8f, .15f), D = b.v(.8f, .12f), H = b.v(.76f, .05f), t = .05f;
    const int planks = b.detail == 2 ? 1 : 3;
    const float pw = D / planks, gap = b.fine() ? .004f : 0.f;
    for (int i = 0; i < planks; ++i)
        b.box(M::Wood, {0, H - t * .5f, -D * .5f + pw * (i + .5f)}, {L * .5f, t * .5f, pw * .5f - gap}, 1 + i);
    const float tx = L * .5f - .28f;
    for (float x : {-tx, tx}) {
        b.box(M::Wood, {x, H - t - .03f, 0}, {.04f, .03f, D * .5f - .04f}, 10);
        b.box(M::Wood, {x, .035f, 0}, {.045f, .035f, D * .42f}, 11);
        for (float s : {-1.f, 1.f})
            b.beam(M::Wood, {x, .06f, s * D * .34f}, {x, H - t - .05f, s * D * .12f}, .035f, .03f, 12);
    }
    b.box(M::Wood, {0, .26f, 0}, {tx + .08f, .035f, .025f}, 13);
    if (b.fine()) for (float x : {-tx - .1f, tx + .1f}) b.box(M::Wood, {x, .26f, 0}, {.012f, .055f, .014f}, 14);
    b.socket("surface", {0, H, 0}, {0, 1, 0});
}

void bench(Builder& b) {
    const float L = b.v(1.5f, .15f), D = b.v(.30f, .1f), H = b.v(.46f, .06f), t = .055f;
    b.box(M::Wood, {0, H - t * .5f, 0}, {L * .5f, t * .5f, D * .5f}, 1);
    for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f}) {
        const Vec3 top{sx * (L * .5f - .16f), H - t, sz * D * .22f};
        b.cyl(M::Wood, grounded({sx * (L * .5f - .06f), 0, sz * D * .45f}, top, .026f), top, .026f, .03f, b.rs(2), 2);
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
    b.lathe(M::Wood, at({0, H - t, 0}), {{R * .94f, 0}, {R, t * .45f}, {R * .97f, t}}, b.rs(), 1, caps);
    Vec3 foot[3], top[3];
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        top[k] = d * (R * .55f) + Vec3{0, H - t, 0};
        foot[k] = grounded(d * (R * 1.08f), top[k], .022f);
        b.cyl(M::Wood, foot[k], top[k], .022f, .026f, b.rs(2), 2 + k);
    }
    if (b.mid()) {
        const float f = .17f / (H - t);
        for (int k = 0; k < 3; ++k)
            b.cyl(M::Wood, lerp(foot[k], top[k], f), lerp(foot[(k + 1) % 3], top[(k + 1) % 3], f), .012f, .012f,
                  b.rs(3), 6);
    }
    b.cylindrical = true;
    b.socket("seat", {0, H, 0}, {0, 1, 0});
}

void chair(Builder& b) {
    const float W = b.v(.46f, .08f), D = b.v(.42f, .08f), H = b.v(.45f, .05f), BH = b.v(1.f, .08f), t = .04f;
    b.box(M::Wood, {0, H - t * .5f, 0}, {W * .5f, t * .5f, D * .5f}, 1);
    for (float s : {-1.f, 1.f}) {
        b.box(M::Wood, {s * (W * .5f - .03f), (H - t) * .5f, D * .5f - .03f}, {.025f, (H - t) * .5f, .025f}, 2);
        b.box(M::Wood, {s * (W * .5f - .03f), BH * .5f, -D * .5f + .03f}, {.028f, BH * .5f, .028f}, 3);
        if (b.fine()) {
            Builder::LatheOpts caps; caps.capEnd = true;
            b.lathe(M::Wood, at({s * (W * .5f - .03f), BH, -D * .5f + .03f}),
                    {{.02f, 0}, {.032f, .02f}, {.026f, .04f}, {.006f, .055f}}, b.rs(2), 4, caps);
        }
    }
    if (b.mid()) {
        for (float y : {H + .2f, H + .36f, BH - .06f})
            b.box(M::Wood, {0, y, -D * .5f + .03f}, {W * .5f - .03f, .035f, .012f}, 5 + static_cast<unsigned>(y * 10));
        b.box(M::Wood, {0, .15f, D * .5f - .03f}, {W * .5f - .03f, .015f, .015f}, 9);
        for (float s : {-1.f, 1.f}) b.box(M::Wood, {s * (W * .5f - .03f), .12f, 0}, {.015f, .015f, D * .5f - .03f}, 9);
    } else {
        b.box(M::Wood, {0, (H + BH) * .5f, -D * .5f + .03f}, {W * .5f - .03f, (BH - H) * .5f - .03f, .012f}, 5);
    }
    b.socket("seat", {0, H, .02f}, {0, 0, 1});
}

void bed(Builder& b) {
    const float L = b.v(2.f, .08f), W = b.v(1.f, .12f), HH = b.v(.95f, .1f), HF = b.v(.6f, .1f);
    for (float sz : {-1.f, 1.f}) {
        b.box(M::Wood, {-L * .5f, HH * .5f, sz * W * .5f}, {.05f, HH * .5f, .05f}, 1);
        b.box(M::Wood, {L * .5f, HF * .5f, sz * W * .5f}, {.05f, HF * .5f, .05f}, 2);
        b.box(M::Wood, {0, .32f, sz * W * .5f}, {L * .5f - .05f, .07f, .025f}, 3);
        if (b.fine()) for (float x : {-L * .5f, L * .5f}) {
            Builder::LatheOpts caps; caps.capEnd = true;
            b.lathe(M::Wood, at({x, x < 0 ? HH : HF, sz * W * .5f}), {{.03f, 0}, {.045f, .03f}, {.008f, .07f}},
                    b.rs(2), 4, caps);
        }
    }
    for (float x : {-L * .5f, L * .5f}) b.box(M::Wood, {x, .32f, 0}, {.025f, .07f, W * .5f - .05f}, 5);
    const int boards = b.mid() ? 3 : 1;
    const float hb = (HH - .5f) / boards;
    for (int i = 0; i < boards; ++i)
        b.box(M::Wood, {-L * .5f, .45f + hb * (i + .5f), 0}, {.02f, hb * .5f - (b.fine() ? .004f : 0.f), W * .5f - .05f}, 6 + i);
    b.box(M::Wood, {L * .5f, (.4f + HF - .04f) * .5f, 0}, {.02f, (HF - .44f) * .5f, W * .5f - .05f}, 9);
    b.box(M::Cloth, {0, .43f, 0}, {L * .5f - .04f, .08f, W * .5f - .04f}, 10);
    b.box(M::Cloth, {-L * .5f + .26f, .545f, 0}, {.14f, .04f, W * .3f}, 11);
    b.dye = {.62f, .30f, .22f}; // madder-dyed wool blanket
    b.box(M::Cloth, {.18f, .52f, 0}, {L * .5f - .26f, .012f, W * .5f - .02f}, 12);
    if (b.mid()) for (float sz : {-1.f, 1.f})
        b.box(M::Cloth, {.18f, .45f, sz * (W * .5f - .02f)}, {L * .5f - .26f, .075f, .01f}, 13);
    b.dye = {1, 1, 1};
    b.socket("sleep", {0, .53f, 0}, {0, 1, 0});
    b.socket("head", {-L * .5f + .26f, .59f, 0}, {1, 0, 0});
}

void shelf(Builder& b) {
    const float W = b.v(.9f, .1f), H = b.v(1.6f, .1f), D = b.v(.34f, .1f), t = .025f;
    const int n = 4;
    for (float s : {-1.f, 1.f}) b.box(M::Wood, {s * (W * .5f - t * .5f), H * .5f, 0}, {t * .5f, H * .5f, D * .5f}, 1);
    for (int i = 0; i < n; ++i) {
        const float y = .08f + i * (H - .08f - t * .5f) / (n - 1);
        b.box(M::Wood, {0, y, 0}, {W * .5f - t, t * .5f, D * .5f - .01f}, 2 + i);
        char name[16];
        std::snprintf(name, sizeof name, "shelf_%d", i);
        b.socket(name, {0, y + t * .5f, 0}, {0, 1, 0});
    }
    if (b.mid()) {
        b.box(M::Wood, {0, .035f, D * .5f - .012f}, {W * .5f - t, .035f, .01f}, 7);
        b.beam(M::Wood, {-W * .5f + t, .1f, -D * .5f + .008f}, {W * .5f - t, H - .1f, -D * .5f + .008f}, .007f, .03f, 8, {0, 0, 1});
        if (b.fine())
            b.beam(M::Wood, {W * .5f - t, .1f, -D * .5f + .022f}, {-W * .5f + t, H - .1f, -D * .5f + .022f}, .007f, .03f, 9, {0, 0, 1});
    }
}

// ---------------------------------------------------------------- doors
/// Ring pull on a door face (front: +z), ring plane parallel to the face.
void ringPull(Builder& b, Vec3 c, float face) {
    b.box(M::Iron, c, {.03f, .04f, .004f}, 40);
    b.torus(M::Iron, rotX(c + Vec3{0, -.05f, face * .01f}, kPi * .5f), .045f, .006f, b.rs(), 5, 41);
}

void plankDoor(Builder& b) {
    const float W = b.v(.95f, .06f), H = b.v(2.f, .05f), lt = .045f, fw = .1f, fd = .22f;
    b.parts[0].name = "frame";
    for (float s : {-1.f, 1.f}) {
        b.box(M::Wood, {s * (W * .5f + fw * .5f), H * .5f, 0}, {fw * .5f, H * .5f, fd * .5f}, 1);
        b.collider({s * (W * .5f + fw * .5f), H * .5f, 0}, {fw * .5f, H * .5f, fd * .5f});
    }
    b.box(M::Wood, {0, H + fw * .5f, 0}, {W * .5f + fw, fw * .5f, fd * .5f}, 2);
    b.collider({0, H + fw * .5f, 0}, {W * .5f + fw, fw * .5f, fd * .5f});
    b.box(M::Stone, {0, .012f, 0}, {W * .5f, .012f, fd * .5f}, 3);

    b.part("leaf", PropJoint::Hinge, {-W * .5f + .005f, 0, 0}, {0, 1, 0}, 0.f, 1.75f);
    const int planks = b.mid() ? 5 : 1;
    const float w = W - .01f, pw = w / planks, gap = b.fine() ? .003f : 0.f;
    for (int i = 0; i < planks; ++i)
        b.box(M::Wood, {-w * .5f + pw * (i + .5f), (H + .01f) * .5f, 0}, {pw * .5f - gap, (H - .03f) * .5f, lt * .5f}, 10 + i);
    b.collider({0, (H + .01f) * .5f, 0}, {w * .5f, (H - .03f) * .5f, lt * .5f + .02f});
    const float bz = -lt * .5f - .0125f;
    if (b.mid()) {
        for (float y : {.35f, H - .4f}) {
            b.box(M::Wood, {0, y, bz}, {w * .5f - .05f, .06f, .0125f}, 20);
            b.box(M::Iron, {-w * .5f + .3f * W, y, lt * .5f + .004f}, {.3f * W, .022f, .004f}, 21);
            if (b.fine()) for (int k = 0; k < 4; ++k)
                b.box(M::Iron, {-w * .5f + .08f + k * .16f * W, y, lt * .5f + .009f}, {.006f, .006f, .003f}, 22);
        }
        ringPull(b, {w * .5f - .15f, 1.05f, lt * .5f + .004f}, 1.f);
    }
    if (b.fine()) {
        b.beam(M::Wood, {-w * .5f + .12f, .42f, bz}, {w * .5f - .12f, H - .47f, bz}, .0125f, .05f, 23, {0, 0, 1});
        ringPull(b, {w * .5f - .15f, 1.05f, -lt * .5f - .029f}, -1.f);
    }
    b.socket("handle_front", {w * .5f - .15f, 1.f, lt * .5f + .06f});
    b.socket("handle_back", {w * .5f - .15f, 1.f, -lt * .5f - .06f}, {0, 0, -1});
    b.socket("hinge", {-W * .5f, H * .5f, 0}, {0, 1, 0});
    b.socket("opening", {0, H * .5f, 0});
}

void archedDoor(Builder& b) {
    const float W = b.v(1.1f, .08f), Hs = b.v(1.75f, .06f), R = W * .5f, st = .26f, fd = .45f, lt = .06f;
    b.parts[0].name = "frame";
    // Stone jambs, block courses at LOD 0.
    const int courses = b.fine() ? std::max(3, static_cast<int>(Hs / .36f)) : 1;
    const float ch = Hs / courses, g = b.fine() ? .006f : 0.f;
    for (float s : {-1.f, 1.f}) {
        for (int k = 0; k < courses; ++k) {
            const float bw = (b.fine() && (k % 2)) ? st * 1.25f : st;
            b.box(M::Stone, {s * (R + bw * .5f), ch * (k + .5f), 0}, {bw * .5f - g, ch * .5f - g, fd * .5f},
                  static_cast<unsigned>(k * 2 + (s > 0)));
        }
        b.collider({s * (R + st * .5f), Hs * .5f, 0}, {st * .5f, Hs * .5f, fd * .5f});
    }
    const int vous = b.fine() ? 9 : b.mid() ? 7 : 5;
    const float da = b.fine() ? .006f / R : 0.f;
    for (int k = 0; k < vous; ++k) {
        const float a0 = kPi * k / vous + da, a1 = kPi * (k + 1) / vous - da;
        const float ro = R + st + (k == vous / 2 ? .06f : 0.f);
        Poly q{{R * dm::cos(a0), R * dm::sin(a0)}, {ro * dm::cos(a0), ro * dm::sin(a0)},
               {ro * dm::cos(a1), ro * dm::sin(a1)}, {R * dm::cos(a1), R * dm::sin(a1)}};
        b.prism(M::Stone, at({0, Hs, 0}), q, fd * .5f, 30 + k);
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
        b.prism(M::Wood, at({}), clipX(arch, -r + pw * i + gap, -r + pw * (i + 1) - gap), lt * .5f, 60 + i);
    b.collider({0, (Hs + r) * .5f, 0}, {r, (Hs + r) * .5f, lt * .5f + .02f});
    if (b.mid()) {
        for (float y : {.35f, 1.f, Hs - .1f}) {
            b.box(M::Iron, {-r + .85f * r, y, lt * .5f + .004f}, {.85f * r, .025f, .004f}, 70);
            if (b.fine()) for (int k = 0; k < 6; ++k)
                b.box(M::Iron, {-r + .1f + k * .3f * r, y, lt * .5f + .01f}, {.008f, .008f, .004f}, 71);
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
    }
    b.part("lid", PropJoint::Hinge, {0, t, -D * .5f + .005f}, {-1, 0, 0}, 0.f, 1.9f);
    const int planks = b.mid() ? 4 : 1;
    const float w = W - .01f, pw = w / planks, gap = b.fine() ? .003f : 0.f;
    for (int i = 0; i < planks; ++i)
        b.box(M::Wood, {-w * .5f + pw * (i + .5f), t - .02f, 0}, {pw * .5f - gap, .02f, D * .5f - .005f}, 10 + i);
    b.collider({0, t - .02f, 0}, {w * .5f, .02f, D * .5f});
    if (b.mid()) {
        for (float z : {-D * .3f, D * .3f}) b.box(M::Wood, {0, t - .0525f, z}, {w * .5f - .05f, .0125f, .04f}, 20);
        for (float x : {-W * .3f, W * .3f}) b.box(M::Iron, {x, t + .003f, -D * .5f + .15f}, {.022f, .003f, .15f}, 21);
        b.torus(M::Iron, at({0, t + .007f, D * .5f - .12f}), .045f, .006f, b.rs(), 5, 22);
    }
    if (b.fine()) b.box(M::Iron, {0, t + .004f, D * .5f - .17f}, {.012f, .004f, .012f}, 23);
    b.socket("handle", {0, t, D * .5f - .12f}, {0, 1, 0});
    b.socket("hinge", {0, t, -D * .5f}, {1, 0, 0});
    b.socket("opening", {0, 0, 0}, {0, -1, 0});
}

void portcullis(Builder& b) {
    const float W = b.v(2.f, .08f), H = b.v(2.6f, .06f), pw = .35f;
    b.parts[0].name = "frame";
    for (float s : {-1.f, 1.f}) {
        b.box(M::Stone, {s * (W * .5f + pw * .5f), H * .5f, 0}, {pw * .5f, H * .5f, .3f}, 1 + (s > 0));
        b.collider({s * (W * .5f + pw * .5f), H * .5f, 0}, {pw * .5f, H * .5f, .3f});
    }
    // Gatehouse headwall: as tall as the travel, so the raised grille disappears into it.
    const float wall = H - .2f;
    b.box(M::Stone, {0, H + wall * .5f, 0}, {W * .5f + pw, wall * .5f, .3f}, 3);
    b.collider({0, H + wall * .5f, 0}, {W * .5f + pw, wall * .5f, .3f});
    if (b.mid()) b.box(M::Stone, {0, H + .06f, .31f}, {W * .5f + pw, .06f, .02f}, 4);

    b.part("grille", PropJoint::Slide, {0, 0, 0}, {0, 1, 0}, 0.f, H - .3f);
    const int n = b.detail == 2 ? 5 : 7;
    for (int i = 0; i < n; ++i) {
        const float x = -W * .5f + .12f + i * (W - .24f) / (n - 1);
        b.box(M::Wood, {x, (.12f + H + .1f) * .5f, 0}, {.035f, (H + .1f - .12f) * .5f, .035f}, 10 + i);
        b.cyl(M::Iron, {x, .14f, 0}, {x, 0, 0}, .04f, .004f, b.rs(2), 30);
    }
    const int m = b.detail == 2 ? 3 : 5;
    for (int j = 0; j < m; ++j) {
        const float y = .35f + j * (H - .5f) / (m - 1);
        b.box(M::Wood, {0, y, .06f}, {W * .5f - .06f, .03f, .025f}, 20 + j);
        if (b.fine()) for (int i = 0; i < n; ++i)
            b.box(M::Iron, {-W * .5f + .12f + i * (W - .24f) / (n - 1), y, .088f}, {.012f, .012f, .004f}, 31);
    }
    b.collider({0, (H + .1f) * .5f, .02f}, {W * .5f, (H + .1f) * .5f, .07f});
    b.socket("winch", {0, H + wall, 0}, {0, 1, 0});
    b.socket("opening", {0, H * .5f, 0});
}

// ---------------------------------------------------------------- tools (lying along +X)
void hammer(Builder& b) {
    const float Lh = b.v(.34f, .1f), hz = b.v(.065f, .12f), hy = .025f;
    b.cyl(M::Wood, {-Lh * .5f, hy, 0}, {Lh * .5f, hy, 0}, .017f, .015f, b.rs(2), 1);
    b.box(M::Iron, {Lh * .5f, hy, 0}, {.024f, hy, hz}, 2);
    if (b.mid()) {
        b.cyl(M::Iron, {Lh * .5f, hy, hz}, {Lh * .5f, hy, hz + .012f}, .023f, .02f, b.rs(2), 3);
        b.box(M::Iron, {Lh * .5f, hy, -hz - .015f}, {.017f, .01f, .015f}, 4);
    }
    if (b.fine()) b.box(M::Wood, {Lh * .5f, hy * 2.f + .002f, 0}, {.01f, .002f, .012f}, 5);
    b.socket("grip", {-Lh * .3f, hy, 0}, {1, 0, 0});
    b.socket("strike", {Lh * .5f, hy, hz + .012f});
}

void axe(Builder& b) {
    const float Lh = b.v(.75f, .1f), r = .018f, y = r * 1.3f;
    b.cyl(M::Wood, {-Lh * .5f, y, 0}, {Lh * .5f, y, 0}, r * 1.05f, r * .95f, b.rs(2), 1);
    if (b.fine()) b.cyl(M::Wood, {-Lh * .5f - .02f, y, 0}, {-Lh * .5f + .01f, y, 0}, r * 1.3f, r * 1.2f, b.rs(2), 2);
    const float hx = Lh * .5f - .035f;
    b.box(M::Iron, {hx, y, 0}, {.035f, y, .028f}, 3);
    Frame f; f.o = {hx, .008f, .02f}; f.x = {1, 0, 0}; f.y = {0, 0, 1}; f.z = {0, -1, 0};
    b.prism(M::Iron, f, {{-.022f, 0}, {.022f, 0}, {.07f, .15f}, {0, .17f}, {-.06f, .15f}}, .007f, 4);
    if (b.mid()) b.box(M::Iron, {hx, y, -.04f}, {.025f, y * .9f, .014f}, 5);
    b.socket("grip", {-Lh * .3f, y, 0}, {1, 0, 0});
    b.socket("edge", {hx, .008f, .19f});
}

void pitchfork(Builder& b) {
    const float Lh = b.v(1.4f, .08f), r = .017f, y = r * 1.25f;
    b.cyl(M::Wood, {-Lh * .5f, y, 0}, {Lh * .5f - .04f, y, 0}, r, r, b.rs(2), 1);
    if (b.mid()) b.cyl(M::Iron, {Lh * .5f - .12f, y, 0}, {Lh * .5f + .02f, y, 0}, y, y, b.rs(2), 2);
    b.box(M::Iron, {Lh * .5f + .03f, y, 0}, {.015f, .012f, .1f}, 3);
    for (float z : {-.09f, 0.f, .09f})
        b.cyl(M::Iron, {Lh * .5f + .03f, y, z}, {Lh * .5f + .34f, y + .006f, z}, .009f, .002f, b.rs(3), 4);
    b.socket("grip", {-Lh * .2f, y, 0}, {1, 0, 0});
    b.socket("tip", {Lh * .5f + .34f, y, 0}, {1, 0, 0});
}

void shovel(Builder& b) {
    const float Lh = b.v(.95f, .08f), r = .0198f;
    b.cyl(M::Wood, {-Lh * .5f, r, 0}, {Lh * .5f, r, 0}, r / 1.1f, r, b.rs(2), 1);
    b.cyl(M::Wood, {-Lh * .5f - .02f, r, -.07f}, {-Lh * .5f - .02f, r, .07f}, .016f, .016f, b.rs(2), 2);
    b.box(M::Wood, {Lh * .5f + .14f, .012f, 0}, {.15f, .012f, .115f}, 3);
    if (b.mid()) b.box(M::Iron, {Lh * .5f + .29f, .013f, 0}, {.02f, .013f, .12f}, 4);
    if (b.fine()) for (float s : {-1.f, 1.f})
        b.box(M::Iron, {Lh * .5f + .15f, .013f, s * .117f}, {.14f, .013f, .006f}, 5);
    b.socket("grip", {-Lh * .5f - .02f, r, 0}, {1, 0, 0});
    b.socket("edge", {Lh * .5f + .31f, .012f, 0}, {1, 0, 0});
}

void anvil(Builder& b) {
    const float Hs = b.v(.5f, .1f);
    Builder::LatheOpts bark; bark.capStart = bark.capEnd = true; bark.wobble = .04f;
    b.lathe(M::Wood, at({}), {{.27f, 0}, {.25f, .06f}, {.24f, Hs}}, b.rs(), 1, bark);
    if (b.mid()) {
        Builder::LatheOpts band; band.wobble = .04f;
        b.lathe(M::Iron, at({}), {{.247f, .08f}, {.258f, .085f}, {.258f, .115f}, {.247f, .12f}}, b.rs(), 2, band);
    }
    b.box(M::Iron, {0, Hs + .04f, 0}, {.16f, .04f, .12f}, 3);
    b.box(M::Iron, {0, Hs + .12f, 0}, {.09f, .04f, .07f}, 3);
    b.box(M::Iron, {0, Hs + .21f, 0}, {.2f, .05f, .075f}, 3);
    b.cyl(M::Iron, {.2f, Hs + .22f, 0}, {.42f, Hs + .24f, 0}, .055f, .008f, b.rs(), 4);
    if (b.mid()) b.box(M::Iron, {-.24f, Hs + .225f, 0}, {.04f, .035f, .06f}, 5);
    if (b.fine()) b.box(M::Iron, {-.12f, Hs + .262f, 0}, {.014f, .002f, .014f}, 6);
    b.socket("work_surface", {0, Hs + .26f, 0}, {0, 1, 0});
    b.socket("horn", {.42f, Hs + .24f, 0}, {1, 0, 0});
}

// ---------------------------------------------------------------- containers
void barrel(Builder& b) {
    const float H = b.v(.9f, .08f), r0 = b.v(.27f, .08f), rb = r0 * 1.22f, ri = r0 - .015f;
    auto radius = [&](float y) { return r0 + (rb - r0) * dm::sin(kPi * y / H); };
    const int rows = b.fine() ? 8 : b.mid() ? 6 : 4;
    std::vector<Vec2> outer;
    for (int i = 0; i <= rows; ++i) { const float y = H * i / rows; outer.push_back({radius(y), y}); }
    if (b.mid()) {
        std::vector<Vec2> path{{ri, .03f}, {ri, 0}};
        path.insert(path.end(), outer.begin(), outer.end());
        path.push_back({ri, H}); path.push_back({ri, H - .03f});
        if (b.fine()) {
            const int staves = 16;
            for (int k = 0; k < staves; ++k) {
                Builder::LatheOpts o; o.a0 = kTwoPi * k / staves; o.a1 = kTwoPi * (k + 1) / staves;
                b.lathe(M::Wood, at({}), path, 2, 1 + k, o);
            }
        } else {
            b.lathe(M::Wood, at({}), path, b.rs(), 1);
        }
        b.cyl(M::Wood, {0, .03f, 0}, {0, H - .03f, 0}, ri, ri, b.rs(), 20);
    } else {
        Builder::LatheOpts caps; caps.capStart = caps.capEnd = true;
        b.lathe(M::Wood, at({}), outer, b.rs(), 1, caps);
    }
    std::vector<float> hoops = b.mid() ? std::vector<float>{.05f, H * .27f, H * .73f, H - .05f}
                                       : std::vector<float>{H * .27f, H * .73f};
    for (float y : hoops) {
        const float y0 = y - .018f, y1 = y + .018f, rr = std::max(radius(y0), radius(y1)) + .001f;
        b.lathe(M::Iron, at({}), {{rr, y0}, {rr + .006f, y0 + .004f}, {rr + .006f, y1 - .004f}, {rr, y1}}, b.rs(), 21);
    }
    if (b.fine()) b.cyl(M::Wood, {0, H * .5f, rb - .01f}, {0, H * .5f, rb + .008f}, .025f, .025f, b.rs(2), 22);
    b.cylindrical = true;
    b.socket("top", {0, H, 0}, {0, 1, 0});
    b.socket("tap", {0, .12f, radius(.12f)});
}

void chest(Builder& b) {
    const float W = b.v(.9f, .1f), D = b.v(.5f, .1f), Hb = b.v(.42f, .08f);
    const float y0 = b.mid() ? .03f : 0.f;
    const int planks = b.fine() ? 3 : 1;
    const float ph = (Hb - y0) / planks, gap = b.fine() ? .002f : 0.f;
    for (int i = 0; i < planks; ++i)
        b.box(M::Wood, {0, y0 + ph * (i + .5f), 0}, {W * .5f, ph * .5f - gap, D * .5f}, 1 + i);
    if (b.mid()) {
        for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
            b.box(M::Wood, {sx * (W * .5f - .045f), .015f, sz * (D * .5f - .045f)}, {.045f, .015f, .045f}, 5);
        for (float x : {-W * .3f, W * .3f}) for (float s : {-1.f, 1.f})
            b.box(M::Iron, {x, (Hb + y0) * .5f, s * (D * .5f + .004f)}, {.025f, (Hb - y0) * .5f, .004f}, 6);
        b.box(M::Iron, {0, Hb - .07f, D * .5f + .006f}, {.05f, .06f, .006f}, 7);
    }
    if (b.fine()) {
        b.box(M::Iron, {0, Hb - .09f, D * .5f + .0125f}, {.005f, .012f, .001f}, 8);
        for (float s : {-1.f, 1.f}) {
            b.box(M::Iron, {s * (W * .5f + .004f), Hb - .1f, 0}, {.004f, .025f, .04f}, 9);
            b.torus(M::Iron, rotZ({s * (W * .5f + .012f), Hb - .15f, 0}, -kPi * .5f), .04f, .006f, b.rs(), 5, 9);
            for (float sz : {-1.f, 1.f})
                b.box(M::Iron, {s * (W * .5f - .05f), y0 + .06f, sz * (D * .5f + .004f)}, {.05f, .05f, .004f}, 10);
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
    const int na = b.fine() ? 10 : b.mid() ? 6 : 3;
    b.prism(M::Wood, lf, segment(Rr, na), W * .5f + .01f, 12);
    if (b.mid()) {
        for (float x : {-W * .3f, W * .3f}) {
            Frame sf = lf; sf.o.x = x;
            b.prism(M::Iron, sf, segment(Rr + .006f, na), .025f, 13);
        }
        b.box(M::Iron, {0, Hb - .01f, D * .5f + .012f}, {.02f, .05f, .004f}, 14);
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
        b.dye = {.8f, .8f, .8f};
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
            b.box(M::Wood, {0, y, s * (D * .5f - .012f)}, {W * .5f - .04f, ph * .5f - .003f, .008f}, 10 + i);
            b.box(M::Wood, {s * (W * .5f - .012f), y, 0}, {.008f, ph * .5f - .003f, D * .5f - .04f}, 13 + i);
            b.box(M::Wood, {0, H - .012f, -D * .5f + .04f + pd * (i + .5f)}, {W * .5f - .04f, .008f, pd * .5f - .003f}, 16 + i);
        }
        for (float s : {-1.f, 1.f})
            b.beam(M::Wood, {-W * .5f + .04f, .04f, s * (D * .5f - .006f)}, {W * .5f - .04f, H - .04f, s * (D * .5f - .006f)},
                   .006f, .03f, 20, {0, 0, 1});
    }
    b.socket("top", {0, H, 0}, {0, 1, 0});
}

void bucket(Builder& b) {
    const float H = b.v(.32f, .08f), rb = b.v(.13f, .08f), rt = rb * 1.22f;
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    b.lathe(M::Wood, at({}), {{rb, 0}, {rt, H}, {rt - .012f, H}, {rb - .012f, .025f}}, b.rs(), 1, o);
    std::vector<float> hoops = b.mid() ? std::vector<float>{.045f, H - .06f} : std::vector<float>{H - .06f};
    for (float y : hoops) {
        const float rr = rb + (rt - rb) * (y + .015f) / H + .001f;
        b.lathe(M::Iron, at({}), {{rr - .003f, y - .015f}, {rr + .004f, y - .012f}, {rr + .004f, y + .012f}, {rr, y + .015f}}, b.rs(), 2);
    }
    if (b.mid()) b.torus(M::Iron, rotX({0, H - .03f, 0}, kPi * .5f), rt + .012f, .005f, b.rs(), 5, 3, kPi, kTwoPi);
    if (b.fine()) for (float s : {-1.f, 1.f}) b.box(M::Iron, {s * (rt + .006f), H - .04f, 0}, {.006f, .025f, .012f}, 4);
    b.cylindrical = true;
    b.socket("handle", {0, H + rt - .02f, 0}, {0, 1, 0});
    b.socket("fill", {0, H - .02f, 0}, {0, 1, 0});
}

void sack(Builder& b) {
    const float H = b.v(.62f, .1f), R = b.v(.22f, .1f);
    std::vector<Vec2> body = b.detail == 2
        ? std::vector<Vec2>{{R * .82f, 0}, {R, H * .3f}, {R * .7f, H * .8f}, {R * .2f, H * .93f}}
        : std::vector<Vec2>{{R * .82f, 0}, {R * .98f, .07f}, {R, H * .3f}, {R * .95f, H * .6f},
                            {R * .7f, H * .8f}, {R * .3f, H * .9f}, {R * .2f, H * .93f}};
    b.dye = {.82f, .72f, .52f}; // undyed burlap
    Builder::LatheOpts o; o.capStart = true; o.wobble = .07f;
    b.lathe(M::Cloth, at({}), body, b.rs(), 1, o);
    Builder::LatheOpts tuft; tuft.capEnd = true; tuft.wobble = .15f;
    b.lathe(M::Cloth, at({}), {{R * .2f, H * .93f}, {R * .36f, H * .98f}, {R * .26f, H}}, b.rs(2), 2, tuft);
    b.dye = {1, 1, 1};
    if (b.mid()) b.torus(M::Rope, at({0, H * .925f, 0}), R * .22f, .012f, b.rs(), 5, 3);
    b.cylindrical = true;
    b.socket("grab", {0, H * .92f, 0}, {0, 1, 0});
}

// ---------------------------------------------------------------- lighting
void candle(Builder& b, Vec3 base, float h, float r, unsigned salt) {
    b.cyl(M::Wax, base, base + Vec3{0, h, 0}, r, r * .96f, b.rs(2), salt);
    if (b.fine()) {
        b.cyl(M::Wax, base + Vec3{r * .8f, h * .55f, 0}, base + Vec3{r * .95f, h * .95f, 0}, r * .25f, r * .15f, 5, salt + 1);
        b.dye = {.15f, .12f, .1f};
        b.cyl(M::Rope, base + Vec3{0, h, 0}, base + Vec3{0, h + .012f, 0}, .0015f, .001f, 4, 0);
        b.dye = {1, 1, 1};
    }
    b.flame(base + Vec3{0, h + .004f, 0}, .045f);
}

void candlestick(Builder& b) {
    const float Hs = b.v(.22f, .12f), Hc = b.v(.16f, .2f);
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    std::vector<Vec2> path = b.detail == 2
        ? std::vector<Vec2>{{.08f, 0}, {.05f, .02f}, {.015f, .04f}, {.014f, Hs - .02f}, {.05f, Hs - .01f}, {.05f, Hs}}
        : std::vector<Vec2>{{.08f, 0}, {.08f, .01f}, {.05f, .02f}, {.016f, .04f}, {.014f, Hs * .45f},
                            {.026f, Hs * .5f}, {.014f, Hs * .55f}, {.013f, Hs - .02f}, {.05f, Hs - .012f},
                            {.052f, Hs}, {.03f, Hs + .004f}};
    b.lathe(M::Bronze, at({}), path, b.rs(), 1, o);
    candle(b, {0, Hs, 0}, Hc, .018f, 2);
    b.light({0, Hs + Hc + .025f, 0}, .5f, 3.f);
    b.cylindrical = true;
    b.socket("light", {0, Hs + Hc + .025f, 0}, {0, 1, 0});
    b.socket("grip", {0, Hs * .5f, 0}, {0, 1, 0});
}

void lantern(Builder& b) {
    const float S = b.v(.13f, .08f), H = b.v(.34f, .08f), h = H - .1f, yc = .02f + h * .5f;
    b.box(M::Iron, {0, .01f, 0}, {S, .01f, S}, 1);
    for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
        b.box(M::Iron, {sx * (S - .008f), yc, sz * (S - .008f)}, {.008f, h * .5f, .008f}, 2);
    for (float s : {-1.f, 1.f}) {
        b.box(M::Horn, {0, yc, s * (S - .008f)}, {S - .016f, h * .5f, .003f}, 3);
        b.box(M::Horn, {s * (S - .008f), yc, 0}, {.003f, h * .5f, S - .016f}, 3);
        if (b.fine()) {
            b.box(M::Iron, {0, yc, s * (S - .004f)}, {S - .016f, .006f, .002f}, 4);
            b.box(M::Iron, {s * (S - .004f), yc, 0}, {.002f, .006f, S - .016f}, 4);
        }
    }
    Builder::LatheOpts o; o.capStart = o.capEnd = true; o.a0 = kPi * .25f; o.a1 = kPi * 2.25f;
    b.lathe(M::Iron, at({}), {{S * 1.414f + .01f, .02f + h}, {S * .4f, H - .02f}, {.015f, H}}, 4, 5, o);
    if (b.fine()) b.cyl(M::Iron, {0, H, 0}, {0, H + .015f, 0}, .02f, .012f, b.rs(2), 6);
    if (b.mid()) b.torus(M::Iron, rotX({0, H + .04f, 0}, kPi * .5f), .03f, .005f, b.rs(), 5, 7);
    candle(b, {0, .02f, 0}, .1f, .015f, 8);
    b.light({0, .15f, 0}, .7f, 4.f);
    b.socket("hang", {0, H + .07f, 0}, {0, 1, 0});
    b.socket("light", {0, .15f, 0}, {0, 1, 0});
}

void wallTorch(Builder& b) {
    const float len = b.v(.5f, .1f);
    b.box(M::Iron, {0, .12f, .006f}, {.035f, .12f, .006f}, 1);
    if (b.fine()) for (float y : {.03f, .21f}) b.box(M::Iron, {0, y, .014f}, {.006f, .006f, .003f}, 2);
    b.beam(M::Iron, {0, .07f, .012f}, {0, .18f, .125f}, .008f, .008f, 3);
    const Vec3 ring{0, .18f, .15f}, d = fuhgl::math::normalize(Vec3{0, 1, .18f});
    b.torus(M::Iron, at(ring), .03f, .006f, b.rs(), 5, 4);
    const Vec3 bottom = ring - d * (len * .32f), top = ring + d * (len * .68f);
    b.cyl(M::Wood, bottom, top, .016f, .021f, b.rs(2), 5);
    b.dye = {.45f, .38f, .30f};
    b.cyl(M::Rope, top - d * .1f, top + d * .02f, .03f, .032f, b.rs(), 6);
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
                              {R * .33f, Hb - .145f}}, b.rs(), 1, o);
    Vec3 foot[3], top[3];
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        top[k] = d * (R * .62f) + Vec3{0, Hb - .12f, 0};
        foot[k] = d * (R * 1.05f) + Vec3{0, .02f, 0};
        b.cyl(M::Iron, foot[k], top[k], .014f, .016f, b.rs(2), 2);
        if (b.mid()) b.box(M::Iron, foot[k] - Vec3{0, .01f, 0}, {.035f, .01f, .035f}, 3);
    }
    if (b.mid()) {
        const float f = .2f / (Hb - .14f), rr = R * (1.05f + (.62f - 1.05f) * f);
        b.torus(M::Iron, at({0, .02f + (Hb - .14f) * f, 0}), rr, .007f, b.rs(), 4, 4);
        const int coals = b.fine() ? 14 : 6;
        b.dye = {.22f, .2f, .19f};
        for (int i = 0; i < coals; ++i) {
            const float a = kTwoPi * b.hashUnit(100 + i, 1), rad = R * .62f * std::sqrt(b.hashUnit(100 + i, 2));
            const float s = .035f + .03f * b.hashUnit(100 + i, 3);
            b.obox(M::Stone, rotY({rad * dm::cos(a), Hb - .1f + .03f * b.hashUnit(100 + i, 4), rad * dm::sin(a)}, a),
                   {s, s * .7f, s * .8f}, 100 + i);
        }
        b.dye = {1, 1, 1};
        for (int i = 0; i < 3; ++i) {
            const float a = kTwoPi * i / 3.f + .4f;
            b.flame({R * .25f * dm::cos(a), Hb - .07f, R * .25f * dm::sin(a)}, .22f + .06f * b.p.variation * b.hashUnit(200 + i, 1));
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
    const float R = b.v(.45f, .1f), Hc = b.v(1.f, .1f), y = .035f;
    b.torus(M::Wood, at({0, y, 0}), R, .035f, b.rs() * 2, b.mid() ? 6 : 4, 1);
    b.cyl(M::Wood, {0, 0, 0}, {0, .09f, 0}, .05f, .05f, b.rs(), 2);
    const int chains = 4;
    for (int k = 0; k < chains; ++k) {
        const float a = kTwoPi * k / chains + kPi * .25f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        if (b.mid()) b.beam(M::Wood, d * .04f + Vec3{0, y, 0}, d * (R - .02f) + Vec3{0, y, 0}, .018f, .018f, 3, {0, 1, 0});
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
        if (b.mid()) b.cyl(M::Iron, c, c + Vec3{0, .012f, 0}, .03f, .032f, b.rs(2), 6);
        candle(b, c + Vec3{0, b.mid() ? .012f : 0.f, 0}, .12f, .016f, 10 + k * 2);
        char name[16];
        std::snprintf(name, sizeof name, "light_%d", k);
        b.socket(name, c + Vec3{0, .17f, 0}, {0, 1, 0});
    }
    b.light({0, .25f, 0}, 1.6f, 7.f);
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
