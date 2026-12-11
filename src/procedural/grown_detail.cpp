// Shared helpers of the grown-world generators (see grown_detail.hpp).
#include "grown_detail.hpp"
#include <fuhglgraphics/procedural/medieval_props.hpp>
#include <fuhglgraphics/procedural/period_props.hpp>

#include <array>

namespace fuhglgraphics::procedural::grown {
using fuhgl::math::cross;
using fuhgl::math::dot;
using fuhgl::math::length;

void icosphere(int subdiv, std::vector<Vec3>& verts, std::vector<unsigned>& tris) {
    const float t = (1.f + std::sqrt(5.f)) * .5f;
    verts = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
             {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
    for (auto& v : verts) v = fuhgl::math::normalize(v);
    tris = {0, 11, 5, 0, 5, 1, 0, 1, 7, 0, 7, 10, 0, 10, 11, 1, 5, 9, 5, 11, 4, 11, 10, 2, 10, 7, 6, 7, 1, 8,
            3, 9, 4, 3, 4, 2, 3, 2, 6, 3, 6, 8, 3, 8, 9, 4, 9, 5, 2, 4, 11, 6, 2, 10, 8, 6, 7, 9, 8, 1};
    for (int s = 0; s < subdiv; ++s) {
        std::vector<unsigned> next;
        std::vector<std::pair<std::uint64_t, unsigned>> cache;
        auto mid = [&](unsigned a, unsigned b) {
            const std::uint64_t key = (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
            for (const auto& e : cache) if (e.first == key) return e.second;
            verts.push_back(fuhgl::math::normalize(verts[a] + verts[b]));
            const auto id = static_cast<unsigned>(verts.size() - 1);
            cache.push_back({key, id});
            return id;
        };
        for (std::size_t i = 0; i < tris.size(); i += 3) {
            const unsigned a = tris[i], b = tris[i + 1], c = tris[i + 2];
            const unsigned ab = mid(a, b), bc = mid(b, c), ca = mid(c, a);
            next.insert(next.end(), {a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca});
        }
        tris.swap(next);
    }
}

void appendTube(MeshData& out, const std::vector<Vec3>& path, const std::vector<float>& radius,
                const std::vector<Vec3>& color, int sides, bool capStart, bool capEnd) {
    const std::size_t n = path.size();
    if (n < 2 || sides < 3) return;
    MeshOut o{&out};
    // Initial frame perpendicular to the first tangent; parallel transport along the path.
    Vec3 t0 = safeNormalize(path[1] - path[0]);
    Vec3 u = std::fabs(t0.y) < .9f ? safeNormalize(cross(t0, {0, 1, 0})) : safeNormalize(cross(t0, {1, 0, 0}));
    const auto base = static_cast<unsigned>(out.vertexCount());
    Vec3 prevT = t0;
    for (std::size_t i = 0; i < n; ++i) {
        const Vec3 t = i == 0 ? t0 : i + 1 < n ? safeNormalize(path[i + 1] - path[i - 1], prevT) : safeNormalize(path[i] - path[i - 1], prevT);
        // Rotate u by the change of tangent (project and renormalize).
        u = safeNormalize(u - t * dot(u, t), u);
        const Vec3 v = cross(t, u);
        prevT = t;
        const float along = static_cast<float>(i) / static_cast<float>(n - 1);
        for (int k = 0; k < sides; ++k) {
            const float a = kTwoPi * static_cast<float>(k) / static_cast<float>(sides);
            const Vec3 dir = u * dm::cos(a) + v * dm::sin(a);
            o.vertex(path[i] + dir * radius[i], dir, color[i], static_cast<float>(k) / sides, along);
        }
    }
    const auto s = static_cast<unsigned>(sides);
    for (std::size_t i = 0; i + 1 < n; ++i) {
        const unsigned r0 = base + static_cast<unsigned>(i) * s, r1 = r0 + s;
        for (unsigned k = 0; k < s; ++k) {
            const unsigned k1 = (k + 1) % s;
            o.quad(r0 + k, r0 + k1, r1 + k1, r1 + k);
        }
    }
    auto cap = [&](std::size_t i, bool start) {
        const Vec3 t = start ? safeNormalize(path[0] - path[1]) : safeNormalize(path[n - 1] - path[n - 2]);
        const unsigned c = o.vertex(path[i] + t * radius[i] * .4f, t, color[i], .5f, start ? 0.f : 1.f);
        const unsigned r = base + static_cast<unsigned>(i) * s;
        for (unsigned k = 0; k < s; ++k) {
            const unsigned k1 = (k + 1) % s;
            if (start) o.tri(c, r + k1, r + k); else o.tri(c, r + k, r + k1);
        }
    };
    if (capStart) cap(0, true);
    if (capEnd) cap(n - 1, false);
}

void refineMesh(MeshData& m, float maxEdge, int maxLevel) {
    if (maxEdge <= 0 || m.indices.empty()) return;
    constexpr int F = MeshData::kFloatsPerVertex;
    MeshData out;
    out.vertices = m.vertices;
    auto mid = [&](unsigned a, unsigned b) {
        const auto id = static_cast<unsigned>(out.vertexCount());
        for (int k = 0; k < F; ++k)
            out.vertices.push_back(.5f * (out.vertices[static_cast<std::size_t>(a) * F + k] + out.vertices[static_cast<std::size_t>(b) * F + k]));
        // Renormalize the interpolated normal.
        const std::size_t o = static_cast<std::size_t>(id) * F + 3;
        const Vec3 n = safeNormalize({out.vertices[o], out.vertices[o + 1], out.vertices[o + 2]});
        out.vertices[o] = n.x; out.vertices[o + 1] = n.y; out.vertices[o + 2] = n.z;
        return id;
    };
    std::vector<std::pair<std::array<unsigned, 3>, int>> stack;
    for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        stack.push_back({{m.indices[t], m.indices[t + 1], m.indices[t + 2]}, 0});
        while (!stack.empty()) {
            const auto [tri, level] = stack.back();
            stack.pop_back();
            const Vec3 a = vpos(out, tri[0]), b = vpos(out, tri[1]), c = vpos(out, tri[2]);
            const float longest = std::max({fuhgl::math::length(b - a), fuhgl::math::length(c - b), fuhgl::math::length(a - c)});
            if (longest <= maxEdge || level >= maxLevel) {
                out.indices.insert(out.indices.end(), {tri[0], tri[1], tri[2]});
                continue;
            }
            const unsigned ab = mid(tri[0], tri[1]), bc = mid(tri[1], tri[2]), ca = mid(tri[2], tri[0]);
            stack.push_back({{tri[0], ab, ca}, level + 1});
            stack.push_back({{ab, tri[1], bc}, level + 1});
            stack.push_back({{ca, bc, tri[2]}, level + 1});
            stack.push_back({{ab, bc, ca}, level + 1});
        }
    }
    m = std::move(out);
}

std::uint64_t fnv(std::uint64_t h, const void* data, std::size_t n) {
    const auto* b = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}

// ------------------------------------------------------------------ TriangleGrid
void TriangleGrid::build(const std::vector<const MeshData*>& meshes, float cell) {
    tris_.clear();
    cells_.clear();
    cell_ = cell;
    lo_ = {1e30f, 1e30f, 1e30f};
    hi_ = {-1e30f, -1e30f, -1e30f};
    for (const MeshData* m : meshes) {
        if (!m) continue;
        for (std::size_t i = 0; i + 2 < m->indices.size(); i += 3) {
            Tri t{vpos(*m, m->indices[i]), vpos(*m, m->indices[i + 1]), vpos(*m, m->indices[i + 2]), {}};
            const Vec3 c = cross(t.b - t.a, t.c - t.a);
            const float l = length(c);
            if (l < 1e-10f) continue;
            t.n = c / l;
            tris_.push_back(t);
            for (const Vec3& p : {t.a, t.b, t.c}) {
                lo_ = {std::min(lo_.x, p.x), std::min(lo_.y, p.y), std::min(lo_.z, p.z)};
                hi_ = {std::max(hi_.x, p.x), std::max(hi_.y, p.y), std::max(hi_.z, p.z)};
            }
        }
    }
    if (tris_.empty()) return;
    lo_ = lo_ - Vec3{cell, cell, cell};
    hi_ = hi_ + Vec3{cell, cell, cell};
    nx_ = std::max(1, static_cast<int>(std::ceil((hi_.x - lo_.x) / cell)));
    ny_ = std::max(1, static_cast<int>(std::ceil((hi_.y - lo_.y) / cell)));
    nz_ = std::max(1, static_cast<int>(std::ceil((hi_.z - lo_.z) / cell)));
    cells_.assign(static_cast<std::size_t>(nx_) * ny_ * nz_, {});
    for (unsigned i = 0; i < tris_.size(); ++i) {
        const Tri& t = tris_[i];
        const Vec3 mn{std::min({t.a.x, t.b.x, t.c.x}), std::min({t.a.y, t.b.y, t.c.y}), std::min({t.a.z, t.b.z, t.c.z})};
        const Vec3 mx{std::max({t.a.x, t.b.x, t.c.x}), std::max({t.a.y, t.b.y, t.c.y}), std::max({t.a.z, t.b.z, t.c.z})};
        const int x0 = static_cast<int>((mn.x - lo_.x) / cell), x1 = static_cast<int>((mx.x - lo_.x) / cell);
        const int y0 = static_cast<int>((mn.y - lo_.y) / cell), y1 = static_cast<int>((mx.y - lo_.y) / cell);
        const int z0 = static_cast<int>((mn.z - lo_.z) / cell), z1 = static_cast<int>((mx.z - lo_.z) / cell);
        for (int z = z0; z <= std::min(z1, nz_ - 1); ++z)
            for (int y = y0; y <= std::min(y1, ny_ - 1); ++y)
                for (int x = x0; x <= std::min(x1, nx_ - 1); ++x) cells_[static_cast<std::size_t>(cellIndex(x, y, z))].push_back(i);
    }
}

namespace {
// Ericson, Real-Time Collision Detection 5.1.5.
Vec3 closestOnTriangle(Vec3 p, Vec3 a, Vec3 b, Vec3 c) {
    const Vec3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const Vec3 bp = p - b;
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const Vec3 cp = p - c;
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const float denom = 1.f / (va + vb + vc);
    return a + ab * (vb * denom) + ac * (vc * denom);
}
}  // namespace

bool TriangleGrid::closest(Vec3 q, float maxDist, Vec3& point, Vec3& normal) const {
    if (tris_.empty()) return false;
    const int x0 = std::max(0, static_cast<int>((q.x - maxDist - lo_.x) / cell_));
    const int x1 = std::min(nx_ - 1, static_cast<int>((q.x + maxDist - lo_.x) / cell_));
    const int y0 = std::max(0, static_cast<int>((q.y - maxDist - lo_.y) / cell_));
    const int y1 = std::min(ny_ - 1, static_cast<int>((q.y + maxDist - lo_.y) / cell_));
    const int z0 = std::max(0, static_cast<int>((q.z - maxDist - lo_.z) / cell_));
    const int z1 = std::min(nz_ - 1, static_cast<int>((q.z + maxDist - lo_.z) / cell_));
    float best = maxDist * maxDist;
    bool found = false;
    for (int z = z0; z <= z1; ++z)
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
                for (unsigned i : cells_[static_cast<std::size_t>(cellIndex(x, y, z))]) {
                    const Tri& t = tris_[i];
                    const Vec3 c = closestOnTriangle(q, t.a, t.b, t.c);
                    const Vec3 d = q - c;
                    const float d2 = dot(d, d);
                    if (d2 < best) { best = d2; point = c; normal = t.n; found = true; }
                }
    return found;
}

bool TriangleGrid::raycast(Vec3 o, Vec3 d, float maxT, float& tOut, Vec3& normal) const {
    if (tris_.empty()) return false;
    // March the grid cells along the ray (simple fixed steps of half a cell).
    bool hit = false;
    tOut = maxT;
    const float step = cell_ * .5f;
    int lastCell = -1;
    for (float s = 0; s <= maxT + cell_ && s <= tOut + cell_; s += step) {
        const Vec3 p = o + d * s;
        const int x = static_cast<int>((p.x - lo_.x) / cell_), y = static_cast<int>((p.y - lo_.y) / cell_), z = static_cast<int>((p.z - lo_.z) / cell_);
        if (x < 0 || y < 0 || z < 0 || x >= nx_ || y >= ny_ || z >= nz_) continue;
        const int ci = cellIndex(x, y, z);
        if (ci == lastCell) continue;
        lastCell = ci;
        for (unsigned i : cells_[static_cast<std::size_t>(ci)]) {
            const Tri& t = tris_[i];
            const Vec3 e1 = t.b - t.a, e2 = t.c - t.a, pv = cross(d, e2);
            const float det = dot(e1, pv);
            if (std::fabs(det) < 1e-12f) continue;
            const float inv = 1.f / det;
            const Vec3 tv = o - t.a;
            const float u = dot(tv, pv) * inv;
            if (u < 0 || u > 1) continue;
            const Vec3 qv = cross(tv, e1);
            const float v = dot(d, qv) * inv;
            if (v < 0 || u + v > 1) continue;
            const float tt = dot(e2, qv) * inv;
            if (tt > 1e-5f && tt < tOut) { tOut = tt; normal = t.n; hit = true; }
        }
    }
    return hit;
}

void TriangleGrid::triangle(std::size_t i, Vec3& a, Vec3& b, Vec3& c, Vec3& n) const {
    const Tri& t = tris_[i];
    a = t.a; b = t.b; c = t.c; n = t.n;
}

// ---- small meshes shared by ruins and villages
void box(MeshData& m, Vec3 center, Vec3 half, float yaw, float tiltX, float tiltZ, Vec3 color) {
    MeshOut o{&m};
    auto rot = [&](Vec3 v) {
        // tilt about x, then z, then yaw about y
        const float cx = dm::cos(tiltX), sx = dm::sin(tiltX), cz = dm::cos(tiltZ), sz = dm::sin(tiltZ);
        v = {v.x, v.y * cx - v.z * sx, v.y * sx + v.z * cx};
        v = {v.x * cz - v.y * sz, v.x * sz + v.y * cz, v.z};
        const float c = dm::cos(yaw), s = dm::sin(yaw);
        return Vec3{v.x * c + v.z * s, v.y, -v.x * s + v.z * c};
    };
    static const float faces[6][4][3] = {
        {{1, -1, -1}, {1, 1, -1}, {1, 1, 1}, {1, -1, 1}},     {{-1, -1, 1}, {-1, 1, 1}, {-1, 1, -1}, {-1, -1, -1}},
        {{-1, 1, -1}, {-1, 1, 1}, {1, 1, 1}, {1, 1, -1}},     {{-1, -1, 1}, {-1, -1, -1}, {1, -1, -1}, {1, -1, 1}},
        {{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}},     {{1, -1, -1}, {-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}}};
    static const float normals[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int f = 0; f < 6; ++f) {
        const Vec3 n = rot({normals[f][0], normals[f][1], normals[f][2]});
        const Vec3 shade = color * (f == 2 ? 1.08f : f == 3 ? .7f : .92f);
        unsigned id[4];
        for (int k = 0; k < 4; ++k)
            id[k] = o.vertex(center + rot({faces[f][k][0] * half.x, faces[f][k][1] * half.y, faces[f][k][2] * half.z}), n, shade);
        o.quad(id[0], id[1], id[2], id[3]);
    }
}

/// Grass tuft: thin bent blades, both windings.
void tuft(MeshData& m, Rng& rng, Vec3 base, float height, Vec3 tint) {
    MeshOut o{&m};
    const int blades = 5 + static_cast<int>(rng.unit() * 6);
    for (int b = 0; b < blades; ++b) {
        const float a = rng.range(0, kTwoPi), r = rng.range(0, .07f);
        const Vec3 root = base + Vec3{dm::cos(a) * r, 0, dm::sin(a) * r};
        const float lean = rng.range(.15f, .5f), dir = rng.range(0, kTwoPi), h = height * rng.range(.6f, 1.15f);
        const Vec3 tip = root + Vec3{dm::cos(dir) * lean * h, h, dm::sin(dir) * lean * h};
        const Vec3 mid = root + Vec3{dm::cos(dir) * lean * h * .35f, h * .55f, dm::sin(dir) * lean * h * .35f};
        const Vec3 side = Vec3{-dm::sin(dir), 0, dm::cos(dir)} * .012f;
        const Vec3 n = safeNormalize(cross(side, tip - root));
        const Vec3 cb = tint * .55f, ct = mix3(tint, Vec3{.75f, .72f, .4f}, rng.unit() * .4f);
        for (int face = 0; face < 2; ++face) {
            const Vec3 nn = face ? n * -1.f : n;
            const unsigned v0 = o.vertex(root - side, nn, cb), v1 = o.vertex(root + side, nn, cb);
            const unsigned v2 = o.vertex(mid + side * .7f, nn, mix3(cb, ct, .6f)), v3 = o.vertex(mid - side * .7f, nn, mix3(cb, ct, .6f));
            const unsigned v4 = o.vertex(tip, nn, ct);
            if (face == 0) { o.quad(v0, v1, v2, v3); o.tri(v3, v2, v4); }
            else { o.quad(v0, v3, v2, v1); o.tri(v3, v4, v2); }
        }
    }
}

/// Irregular flat patch (soil/moss) slightly above the floor.
void patch(MeshData& m, Rng& rng, const math::Noise& noise, Vec3 c, float r, Vec3 color) {
    MeshOut o{&m};
    const int segs = 14;
    const unsigned center = o.vertex(c + Vec3{0, .012f, 0}, {0, 1, 0}, color * .9f);
    for (int k = 0; k < segs; ++k) {
        const float a = kTwoPi * static_cast<float>(k) / segs;
        const float rr = r * (.75f + .45f * noise.perlin2(c.x + dm::cos(a) * 1.3f, c.z + dm::sin(a) * 1.3f) + .15f * rng.unit());
        o.vertex(c + Vec3{dm::cos(a) * rr, .006f, dm::sin(a) * rr}, {0, 1, 0}, color * (1.f + .1f * rng.unit()));
    }
    for (int k = 0; k < segs; ++k) o.tri(center, center + 1 + static_cast<unsigned>((k + 1) % segs), center + 1 + static_cast<unsigned>(k));
}

// ---- period props
DungeonPropPlacement placementOf(Era era, int kind, unsigned seed) {
    DungeonPropPlacement pl;
    pl.era = era; pl.kind = kind; pl.seed = seed; pl.variation = .5f;
    pl.family = era == Era::Medieval ? medievalPropFamilyOf(static_cast<MedievalPropKind>(kind))
              : era == Era::Antique  ? antiquePropFamilyOf(static_cast<AntiquePropKind>(kind))
                                     : modernPropFamilyOf(static_cast<ModernPropKind>(kind));
    const char* k = era == Era::Medieval ? medievalPropKindName(static_cast<MedievalPropKind>(kind))
                  : era == Era::Antique  ? antiquePropKindName(static_cast<AntiquePropKind>(kind))
                                         : modernPropKindName(static_cast<ModernPropKind>(kind));
    pl.assetId = std::string(eraName(era)) + "/" + propFamilyName(pl.family) + "/" + k;
    return pl;
}
Vec3 rotYaw(Vec3 v, float yaw) {
    const float c = dm::cos(yaw), s = dm::sin(yaw);
    return {v.x * c + v.z * s, v.y, -v.x * s + v.z * c};
}
}  // namespace fuhglgraphics::procedural::grown
