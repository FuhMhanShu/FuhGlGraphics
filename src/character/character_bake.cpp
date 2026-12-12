// Character pipeline, step 1 bake: procedural generators -> CharacterAsset (shared topology
// per LOD, body/face/expression/zombie morph targets, joint regressor, bind data, clips,
// material descriptors). Pure CPU, deterministic per seed, multi-threaded projection.

#include <fuhglgraphics/character/character_bake.hpp>
#include <fuhglgraphics/character/character_skinning.hpp>
#include <fuhglgraphics/procedural/hairgen.hpp>
#include <fuhglgraphics/render/hair_cloth.hpp>

#include "../procedural/creature_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <thread>

namespace fuhglgraphics::character {

using fuhgl::math::Quat;
using fuhgl::math::Vec2;
using fuhgl::math::Vec3;
using fuhgl::math::Vec4;
using procedural::Anatomy;
using procedural::BodyPart;
using procedural::Skeleton;
namespace pd = procedural::detail;

namespace {

// --- small helpers ----------------------------------------------------------------------

unsigned threadCount(unsigned requested) {
    if (requested > 0) return requested;
    const unsigned hc = std::thread::hardware_concurrency();
    return hc == 0 ? 1u : std::min(hc, 32u);
}

/// @brief Runs fn(begin, end) over [0, n) in contiguous chunks on up to `threads` threads.
void parallelFor(std::uint32_t n, unsigned threads, const std::function<void(std::uint32_t, std::uint32_t)>& fn) {
    const unsigned t = std::max(1u, std::min(threadCount(threads), std::max(1u, n / 256u)));
    if (t <= 1) {
        fn(0, n);
        return;
    }
    std::vector<std::thread> pool;
    pool.reserve(t);
    const std::uint32_t chunk = (n + t - 1) / t;
    for (unsigned i = 0; i < t; ++i) {
        const std::uint32_t b = i * chunk, e = std::min(n, b + chunk);
        if (b >= e) break;
        pool.emplace_back(fn, b, e);
    }
    for (std::thread& th : pool) th.join();
}

Quat shortestArc(const Vec3& a, const Vec3& b) {
    const float la = fuhgl::math::length(a), lb = fuhgl::math::length(b);
    if (la < 1e-9f || lb < 1e-9f) return Quat{};
    const Vec3 u = a / la, v = b / lb;
    const float d = fuhgl::math::dot(u, v);
    if (d > 0.999999f) return Quat{};
    if (d < -0.999999f) {
        Vec3 ax = fuhgl::math::cross(u, Vec3{1.f, 0.f, 0.f});
        if (fuhgl::math::length(ax) < 1e-4f) ax = fuhgl::math::cross(u, Vec3{0.f, 1.f, 0.f});
        return fuhgl::math::fromAxisAngle(fuhgl::math::kPi, fuhgl::math::normalize(ax));
    }
    const Vec3 c = fuhgl::math::cross(u, v);
    return fuhgl::math::normalize(Quat{c.x, c.y, c.z, 1.f + d});
}

std::uint32_t packRgba8(float r, float g, float b) {
    const auto q = [](float v) {
        return static_cast<std::uint32_t>(std::lround(fuhgl::math::clamp(v, 0.f, 1.f) * 255.f));
    };
    return q(r) | (q(g) << 8) | (q(b) << 16) | (255u << 24);
}

int findNode(const Skeleton& s, const std::string& name) {
    for (std::size_t i = 0; i < s.nodes.size(); ++i)
        if (s.nodes[i].name == name) return static_cast<int>(i);
    return -1;
}

/// @brief Descendant mask of `root` (root included).
std::vector<char> subtreeMask(const Skeleton& s, int root) {
    std::vector<char> in(s.nodes.size(), 0);
    if (root < 0) return in;
    in[static_cast<std::size_t>(root)] = 1;
    for (std::size_t i = static_cast<std::size_t>(root) + 1; i < s.nodes.size(); ++i) {
        const int p = s.nodes[i].parent;
        if (p >= 0 && in[static_cast<std::size_t>(p)]) in[i] = 1;
    }
    return in;
}

float gauss(const Vec3& d, float sigma) {
    return std::exp(-fuhgl::math::dot(d, d) / (sigma * sigma));
}

Vec3 rotateAroundX(const Vec3& v, float ang) {
    const float c = std::cos(ang), s = std::sin(ang);
    return {v.x, v.y * c - v.z * s, v.y * s + v.z * c};
}

// --- base shape, variants ---------------------------------------------------------------

/// @brief Everything that defines one shape on the shared topology.
struct ShapeDef {
    Skeleton skel;
    Anatomy anatomy;
};

/// @brief One body/face/zombie target: info + its shape.
struct ShapeVariant {
    MorphTargetInfo info;
    ShapeDef shape;
};

/// @brief Analytic morph target (facial expressions): displacement at weight 1.
struct AnalyticVariant {
    MorphTargetInfo info;
    std::function<Vec3(const Vec3& p, std::uint8_t material)> displacement;
};

/// @brief Inputs of the generic bake.
struct BakeInput {
    CharacterKind kind = CharacterKind::Human;
    bool zombie = false;
    std::string name;
    unsigned seed = 1u;
    ShapeDef base;
    std::function<void(procedural::SurfaceMasks&)> paint;
    /// @brief Wrinkle masks (8 channels) + roughness offset (-1 = none) of a bind point.
    std::function<void(const Vec3& p, const Vec3& n, std::uint8_t material, float masks[8], float& rough)> face;
    /// @brief Head region resolution of a LOD (0 = no refinement).
    std::function<int(std::size_t lod)> headResolution;
    /// @brief Eyelash ribbons of a LOD (MeshData), empty = none; marked with color alpha 0.
    std::function<fuhgl::render::MeshData(std::size_t lod)> lashes;
    /// @brief Strand hair ribbons of a LOD (MeshData, 11 floats/vertex), empty = none.
    std::function<fuhgl::render::MeshData(std::size_t lod)> hair;
    std::vector<ShapeVariant> variants;
    std::vector<AnalyticVariant> analytic;
    Skeleton posture;          ///< zombie: rest skeleton with the clip posture (raised arms)
    bool hasPosture = false;
    procedural::Gait gait;
    CharacterMaterials materials;
};

// --- head region refinement (clip + zipper stitching) ------------------------------------

namespace {

/// @brief Keeps the part of `s` on one side of y = c (exact clipping: new vertices on the
/// cut edges, shared between neighbor triangles), compacts unused vertices.
procedural::SurfaceMasks clipAtY(const procedural::SurfaceMasks& s, float c, bool keepAbove) {
    constexpr int F = 11;
    const std::uint32_t n = static_cast<std::uint32_t>(s.mesh.vertexCount());
    std::vector<float> side(n);
    for (std::uint32_t v = 0; v < n; ++v) {
        const float y = s.mesh.vertices[static_cast<std::size_t>(v) * F + 1];
        side[v] = keepAbove ? y - c : c - y;
    }
    procedural::SurfaceMasks o;
    o.bmin = s.bmin;
    o.bmax = s.bmax;
    o.mesh.vertices = s.mesh.vertices;
    o.curvature = s.curvature;
    o.material = s.material;
    o.curvature.resize(n, 0.f);
    o.material.resize(n, 0);
    std::unordered_map<std::uint64_t, std::uint32_t> cuts;
    const auto cutVertex = [&](std::uint32_t a, std::uint32_t b) {
        const std::uint64_t key = (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
        const auto it = cuts.find(key);
        if (it != cuts.end()) return it->second;
        const float t = side[a] / (side[a] - side[b]);
        const std::uint32_t id = static_cast<std::uint32_t>(o.mesh.vertices.size() / F);
        for (int k = 0; k < F; ++k) {
            const float va = s.mesh.vertices[static_cast<std::size_t>(a) * F + static_cast<std::size_t>(k)];
            const float vb = s.mesh.vertices[static_cast<std::size_t>(b) * F + static_cast<std::size_t>(k)];
            o.mesh.vertices.push_back(va + (vb - va) * t);
        }
        float* nv = &o.mesh.vertices[static_cast<std::size_t>(id) * F];
        nv[1] = c; // exactly on the plane
        const float nl = std::sqrt(nv[3] * nv[3] + nv[4] * nv[4] + nv[5] * nv[5]);
        if (nl > 1e-12f) { nv[3] /= nl; nv[4] /= nl; nv[5] /= nl; }
        o.curvature.push_back(o.curvature[a] + (o.curvature[b] - o.curvature[a]) * t);
        o.material.push_back(t < 0.5f ? o.material[a] : o.material[b]);
        cuts.emplace(key, id);
        return id;
    };
    for (std::size_t t = 0; t + 2 < s.mesh.indices.size(); t += 3) {
        const std::uint32_t tri[3] = {s.mesh.indices[t], s.mesh.indices[t + 1], s.mesh.indices[t + 2]};
        const bool keep[3] = {side[tri[0]] >= 0.f, side[tri[1]] >= 0.f, side[tri[2]] >= 0.f};
        const int kept = int(keep[0]) + int(keep[1]) + int(keep[2]);
        if (kept == 0) continue;
        if (kept == 3) {
            o.mesh.indices.insert(o.mesh.indices.end(), tri, tri + 3);
            continue;
        }
        std::uint32_t poly[4];
        int np = 0;
        for (int e = 0; e < 3; ++e) {
            const std::uint32_t a = tri[e], b = tri[(e + 1) % 3];
            if (keep[e]) poly[np++] = a;
            if (keep[e] != keep[(e + 1) % 3]) poly[np++] = cutVertex(a, b);
        }
        for (int k = 1; k + 1 < np; ++k) o.mesh.indices.insert(o.mesh.indices.end(), {poly[0], poly[k], poly[k + 1]});
    }
    // compact
    const std::uint32_t total = static_cast<std::uint32_t>(o.mesh.vertices.size() / F);
    std::vector<std::uint32_t> remap(total, 0xFFFFFFFFu);
    procedural::SurfaceMasks c2;
    c2.bmin = o.bmin;
    c2.bmax = o.bmax;
    for (std::uint32_t& i : o.mesh.indices) {
        if (remap[i] == 0xFFFFFFFFu) {
            remap[i] = static_cast<std::uint32_t>(c2.mesh.vertices.size() / F);
            c2.mesh.vertices.insert(c2.mesh.vertices.end(), o.mesh.vertices.begin() + static_cast<std::ptrdiff_t>(i) * F,
                                    o.mesh.vertices.begin() + static_cast<std::ptrdiff_t>(i + 1) * F);
            c2.curvature.push_back(o.curvature[i]);
            c2.material.push_back(o.material[i]);
        }
        c2.mesh.indices.push_back(remap[i]);
    }
    return c2;
}

/// @brief Boundary loops (directed edges without their reverse), each following the edge
/// direction of its triangles. false on a non-manifold boundary vertex.
bool boundaryLoops(const fuhgl::render::MeshData& m, std::vector<std::vector<std::uint32_t>>& loops) {
    loops.clear();
    std::unordered_set<std::uint64_t> edges;
    edges.reserve(m.indices.size() * 2);
    const auto key = [](std::uint32_t a, std::uint32_t b) { return (static_cast<std::uint64_t>(a) << 32) | b; };
    for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3)
        for (int e = 0; e < 3; ++e) edges.insert(key(m.indices[t + static_cast<std::size_t>(e)], m.indices[t + static_cast<std::size_t>((e + 1) % 3)]));
    std::unordered_map<std::uint32_t, std::uint32_t> next;
    for (std::uint64_t e : edges) {
        const std::uint32_t a = static_cast<std::uint32_t>(e >> 32), b = static_cast<std::uint32_t>(e & 0xFFFFFFFFu);
        if (edges.count(key(b, a))) continue;
        if (!next.emplace(a, b).second) return false; // two boundary edges leave one vertex
    }
    std::unordered_set<std::uint32_t> done;
    // deterministic start order
    std::vector<std::uint32_t> starts;
    starts.reserve(next.size());
    for (const auto& kv : next) starts.push_back(kv.first);
    std::sort(starts.begin(), starts.end());
    for (std::uint32_t s0 : starts) {
        if (done.count(s0)) continue;
        std::vector<std::uint32_t> loop;
        std::uint32_t v = s0;
        while (!done.count(v)) {
            done.insert(v);
            loop.push_back(v);
            const auto it = next.find(v);
            if (it == next.end()) return false; // open chain
            v = it->second;
        }
        if (v != s0) return false;
        loops.push_back(std::move(loop));
    }
    return true;
}

} // namespace

} // namespace (public stitching API below)

bool stitchRegionMesh(procedural::SurfaceMasks& body, const procedural::SurfaceMasks& head, float cutY) {
    constexpr int F = 11;
    procedural::SurfaceMasks lower = clipAtY(body, cutY, false);
    const procedural::SurfaceMasks upper = clipAtY(head, cutY, true);
    std::vector<std::vector<std::uint32_t>> lb, ub;
    if (!boundaryLoops(lower.mesh, lb) || !boundaryLoops(upper.mesh, ub)) return false;
    if (lb.size() != 1 || ub.size() != 1) return false;
    const auto onPlane = [&](const procedural::SurfaceMasks& s, const std::vector<std::uint32_t>& loop) {
        for (std::uint32_t v : loop)
            if (std::fabs(s.mesh.vertices[static_cast<std::size_t>(v) * F + 1] - cutY) > 1e-5f) return false;
        return true;
    };
    if (!onPlane(lower, lb[0]) || !onPlane(upper, ub[0]) || lb[0].size() < 3 || ub[0].size() < 3) return false;
    const std::vector<std::uint32_t>& B = lb[0];
    // the upper loop runs the other way round in a manifold; reversed, both run alike
    std::vector<std::uint32_t> H(ub[0].rbegin(), ub[0].rend());
    const auto P = [&](const procedural::SurfaceMasks& s, std::uint32_t v) {
        const float* f = &s.mesh.vertices[static_cast<std::size_t>(v) * F];
        return Vec3{f[0], f[1], f[2]};
    };
    const auto area = [&](const procedural::SurfaceMasks& s, const std::vector<std::uint32_t>& L) {
        double a = 0.0;
        for (std::size_t i = 0; i < L.size(); ++i) {
            const Vec3 p = P(s, L[i]), q = P(s, L[(i + 1) % L.size()]);
            a += static_cast<double>(p.x) * q.z - static_cast<double>(q.x) * p.z;
        }
        return a;
    };
    if ((area(lower, B) > 0.0) != (area(upper, H) > 0.0)) return false;
    // merge: append the upper part
    const std::uint32_t base = static_cast<std::uint32_t>(lower.mesh.vertexCount());
    lower.mesh.vertices.insert(lower.mesh.vertices.end(), upper.mesh.vertices.begin(), upper.mesh.vertices.end());
    lower.curvature.insert(lower.curvature.end(), upper.curvature.begin(), upper.curvature.end());
    lower.material.insert(lower.material.end(), upper.material.begin(), upper.material.end());
    for (std::uint32_t i : upper.mesh.indices) lower.mesh.indices.push_back(base + i);
    // zipper: start at the upper vertex closest to B[0], always take the shorter diagonal
    const std::size_t nb = B.size(), nh = H.size();
    std::size_t j0 = 0;
    float best = 1e30f;
    for (std::size_t j = 0; j < nh; ++j) {
        const float d = fuhgl::math::length(P(upper, H[j]) - P(lower, B[0]));
        if (d < best) { best = d; j0 = j; }
    }
    const auto b = [&](std::size_t i) { return B[i % nb]; };
    const auto h = [&](std::size_t j) { return H[(j0 + j) % nh]; };
    std::size_t i = 0, j = 0;
    while (i < nb || j < nh) {
        bool stepB;
        if (i >= nb) stepB = false;
        else if (j >= nh) stepB = true;
        else {
            const float dB = fuhgl::math::length(P(lower, b(i + 1)) - P(upper, h(j)));
            const float dH = fuhgl::math::length(P(lower, b(i)) - P(upper, h(j + 1)));
            stepB = dB <= dH;
        }
        if (stepB) {
            lower.mesh.indices.insert(lower.mesh.indices.end(), {b(i + 1), b(i), base + h(j)});
            ++i;
        } else {
            lower.mesh.indices.insert(lower.mesh.indices.end(), {b(i), base + h(j), base + h(j + 1)});
            ++j;
        }
    }
    body = std::move(lower);
    return true;
}

bool refineHeadRegion(procedural::SurfaceMasks& surf, const Skeleton& skel, const Anatomy& an, int resolution) {
    const int head = findNode(skel, "head"), chin = findNode(skel, "chin");
    if (head < 0 || chin < 0 || resolution < 16) return false;
    const float hh = 2.f * skel.nodes[static_cast<std::size_t>(head)].radius;
    const float cutY = skel.worldPos(chin).y - 0.2f * hh;
    const std::vector<char> inHead = subtreeMask(skel, head);
    Vec3 mn{1e9f, 1e9f, 1e9f}, mx{-1e9f, -1e9f, -1e9f};
    for (const Skeleton::Prim& pr : skel.prims()) {
        if (pr.carve || pr.node < 0 || !inHead[static_cast<std::size_t>(pr.node)]) continue;
        mn = Vec3{std::fmin(mn.x, pr.aabbMin.x), std::fmin(mn.y, pr.aabbMin.y), std::fmin(mn.z, pr.aabbMin.z)};
        mx = Vec3{std::fmax(mx.x, pr.aabbMax.x), std::fmax(mx.y, pr.aabbMax.y), std::fmax(mx.z, pr.aabbMax.z)};
    }
    if (mx.x < mn.x) return false;
    const float margin = 0.05f * hh + an.fatThickness + 2.f * (an.detailAmp + an.scaleAmp);
    mn = mn - Vec3{margin, margin, margin};
    mx = mx + Vec3{margin, margin, margin};
    mn.y = cutY - 0.06f * hh; // the region only has to reach just below the cut
    // the region must contain the whole body cross-section at the cut (neck + trapezius slope),
    // else it is clipped by its side walls and the stitch sees open boundaries
    {
        const float band = 0.08f * hh;
        for (std::size_t v = 0; v < surf.mesh.vertexCount(); ++v) {
            const float* f = &surf.mesh.vertices[v * 11u];
            if (std::fabs(f[1] - cutY) > band) continue;
            mn.x = std::fmin(mn.x, f[0] - margin); mx.x = std::fmax(mx.x, f[0] + margin);
            mn.z = std::fmin(mn.z, f[2] - margin); mx.z = std::fmax(mx.z, f[2] + margin);
        }
    }
    if (mx.y <= cutY) return false;
    const procedural::SurfaceMasks headSurf = procedural::extractSurfaceRegion(skel, an, resolution, mn, mx);
    if (headSurf.mesh.indices.empty()) return false;
    return stitchRegionMesh(surf, headSurf, cutY);
}

namespace {

// --- LOD streams ------------------------------------------------------------------------

BodyRegion regionOf(const Skeleton& skel, const Vec3& p) {
    for (const Skeleton::Prim& pr : skel.prims()) {
        if (!pr.wound) continue;
        const float minEll = std::fmin(pr.ell.x, std::fmin(pr.ell.y, pr.ell.z));
        if (pd::ellipsoidSdf(p, pr.a, pr.ra, pr.ell) < 0.25f * pr.ra * minEll) return BodyRegion::Wound;
    }
    const int np = pd::nearestPrim(skel, p);
    if (np < 0) return BodyRegion::Body;
    switch (skel.prims()[static_cast<std::size_t>(np)].part) {
        case BodyPart::Head: case BodyPart::Jaw: return BodyRegion::Face;
        case BodyPart::Hair: return BodyRegion::Scalp;
        case BodyPart::Eye: return BodyRegion::Eye;
        case BodyPart::Hand: return BodyRegion::Hand;
        case BodyPart::Foot: return BodyRegion::Foot;
        case BodyPart::Bone: return BodyRegion::Bone;
        default: return BodyRegion::Body;
    }
}

SkinInfluence toInfluence(const anim::SkinWeights& sw, std::size_t v) {
    SkinInfluence s;
    int largest = 0;
    std::uint32_t sum = 0;
    for (int k = 0; k < 4; ++k) {
        const std::size_t i = v * 4 + static_cast<std::size_t>(k);
        s.joint[static_cast<std::size_t>(k)] = sw.joints[i];
        const float w = fuhgl::math::clamp(sw.weights[i], 0.f, 1.f);
        s.weight[static_cast<std::size_t>(k)] = static_cast<std::uint16_t>(std::lround(w * 65535.f));
        sum += s.weight[static_cast<std::size_t>(k)];
        if (sw.weights[i] > sw.weights[v * 4 + static_cast<std::size_t>(largest)]) largest = k;
    }
    // exact partition of unity in unorm16: the largest influence takes the rounding error
    const int fix = static_cast<int>(s.weight[static_cast<std::size_t>(largest)]) + (65535 - static_cast<int>(sum));
    s.weight[static_cast<std::size_t>(largest)] = static_cast<std::uint16_t>(std::clamp(fix, 0, 65535));
    return s;
}

/// @brief Number of latitude rings of the eyeball sphere for a LOD resolution.
int eyeRings(int resolution) { return std::clamp(resolution / 10, 6, 32); }

void appendEyeballs(MeshStreams& m, const Skeleton& skel, int resolution) {
    const int rings = eyeRings(resolution), segs = 2 * rings;
    for (const char* name : {"eyeL", "eyeR"}) {
        const int j = findNode(skel, name);
        if (j < 0) continue;
        const Vec3 c = skel.worldPos(j);
        const float r = 1.08f * skel.nodes[static_cast<std::size_t>(j)].radius; // over the blended body eye
        const std::uint32_t base = m.vertexCount;
        const std::uint32_t add = static_cast<std::uint32_t>((rings + 1) * (segs + 1));
        const std::uint32_t total = base + add;
        // grow every stream (MeshStreams::resize keeps the existing data)
        m.resize(total);
        for (int i = 0; i <= rings; ++i)
            for (int k = 0; k <= segs; ++k) {
                // pole on +Z (gaze), so the cornea gets the densest, regular rings
                const float th = fuhgl::math::kPi * static_cast<float>(i) / static_cast<float>(rings);
                const float ph = 2.f * fuhgl::math::kPi * static_cast<float>(k) / static_cast<float>(segs);
                const Vec3 n{std::sin(th) * std::cos(ph), std::sin(th) * std::sin(ph), std::cos(th)};
                const std::uint32_t v = base + static_cast<std::uint32_t>(i * (segs + 1) + k);
                const Vec3 p = c + n * r;
                m.px[v] = p.x; m.py[v] = p.y; m.pz[v] = p.z;
                m.nx[v] = n.x; m.ny[v] = n.y; m.nz[v] = n.z;
                m.uv[v] = Vec2{static_cast<float>(k) / static_cast<float>(segs), static_cast<float>(i) / static_cast<float>(rings)};
                m.color[v] = 0xFFFFFFFFu;
                m.material[v] = static_cast<std::uint8_t>(procedural::SurfaceMaterial::Eye);
                m.region[v] = BodyRegion::Eye;
                SkinInfluence si;
                si.joint = {static_cast<std::uint16_t>(j), 0, 0, 0};
                si.weight = {65535, 0, 0, 0};
                m.skin[v] = si;
            }
        for (int i = 0; i < rings; ++i)
            for (int k = 0; k < segs; ++k) {
                const std::uint32_t a = base + static_cast<std::uint32_t>(i * (segs + 1) + k);
                const std::uint32_t b = a + static_cast<std::uint32_t>(segs + 1);
                // outward-facing CCW: e_theta x e_phi = e_r (the former order faced inward
                // and was culled, the painted body eye showed instead)
                // the pole rings collapse to one point: skip the zero-area triangle there (its
                // winding is rounding noise and flips with the eye position)
                if (i > 0) m.indices.insert(m.indices.end(), {a, b, a + 1});
                if (i < rings - 1) m.indices.insert(m.indices.end(), {a + 1, b, b + 1});
            }
        m.boundsMin = Vec3{std::fmin(m.boundsMin.x, c.x - r), std::fmin(m.boundsMin.y, c.y - r), std::fmin(m.boundsMin.z, c.z - r)};
        m.boundsMax = Vec3{std::fmax(m.boundsMax.x, c.x + r), std::fmax(m.boundsMax.y, c.y + r), std::fmax(m.boundsMax.z, c.z + r)};
    }
}

/// @brief Eyeball vertices follow their eye joint rigidly in every shape target.
void rigidEyeballs(const MeshStreams& m, const Skeleton& baseSkel, const Skeleton& targetSkel, MorphedMesh& tgt) {
    for (const char* name : {"eyeL", "eyeR"}) {
        const int jb = findNode(baseSkel, name), jt = findNode(targetSkel, name);
        if (jb < 0) continue;
        const Vec3 d = jt >= 0 ? targetSkel.worldPos(jt) - baseSkel.worldPos(jb) : Vec3{0.f, 0.f, 0.f};
        for (std::uint32_t v = 0; v < m.vertexCount; ++v) {
            if (m.region[v] != BodyRegion::Eye || m.skin[v].joint[0] != jb || m.skin[v].weight[0] != 65535) continue;
            tgt.px[v] = m.px[v] + d.x; tgt.py[v] = m.py[v] + d.y; tgt.pz[v] = m.pz[v] + d.z;
            tgt.nx[v] = m.nx[v]; tgt.ny[v] = m.ny[v]; tgt.nz[v] = m.nz[v];
        }
    }
}

/// @brief Appends strand ribbons: region Hair, material Hair, skin weights from the
/// skeleton, tangent = strand direction (from the next vertex pair along the strand).
void appendHair(MeshStreams& m, const fuhgl::render::MeshData& hair, const Skeleton& skel, float blendWidth) {
    const std::uint32_t hn = static_cast<std::uint32_t>(hair.vertexCount());
    if (hn == 0) return;
    const anim::SkinWeights sw = procedural::computeSkinWeights(hair, skel, blendWidth);
    const std::uint32_t base = m.vertexCount;
    m.resize(base + hn);
    for (std::uint32_t i = 0; i < hn; ++i) {
        const float* f = &hair.vertices[static_cast<std::size_t>(i) * 11u];
        const std::uint32_t v = base + i;
        m.px[v] = f[0]; m.py[v] = f[1]; m.pz[v] = f[2];
        m.nx[v] = f[3]; m.ny[v] = f[4]; m.nz[v] = f[5];
        m.color[v] = packRgba8(f[6], f[7], f[8]);
        // P6: hair ribbons carry the strand tag in uv.x (render::kHairUvTag); the character
        // shaders use the plain 0..1 side coordinate
        m.uv[v] = Vec2{render::isHairUv(f[9]) ? f[9] - render::kHairUvTag : f[9], f[10]};
        m.material[v] = static_cast<std::uint8_t>(procedural::SurfaceMaterial::Hair);
        m.region[v] = BodyRegion::Hair;
        m.skin[v] = toInfluence(sw, i);
        m.boundsMin = Vec3{std::fmin(m.boundsMin.x, f[0]), std::fmin(m.boundsMin.y, f[1]), std::fmin(m.boundsMin.z, f[2])};
        m.boundsMax = Vec3{std::fmax(m.boundsMax.x, f[0]), std::fmax(m.boundsMax.y, f[1]), std::fmax(m.boundsMax.z, f[2])};
    }
    for (unsigned int idx : hair.indices) m.indices.push_back(base + idx);
}

/// @brief Strand tangents: direction to the same-side vertex of the next pair along the
/// strand (ribbons are emitted as vertex pairs, v = 0 at the root .. 1 at the tip).
void hairTangents(MeshStreams& m) {
    for (std::uint32_t v = 0; v < m.vertexCount; ++v) {
        if (m.region[v] != BodyRegion::Hair) continue;
        Vec3 d{0.f, -1.f, 0.f};
        if (v + 2 < m.vertexCount && m.region[v + 2] == BodyRegion::Hair && m.uv[v + 2].y > m.uv[v].y)
            d = m.position(v + 2) - m.position(v);
        else if (v >= 2 && m.region[v - 2] == BodyRegion::Hair && m.uv[v - 2].y < m.uv[v].y)
            d = m.position(v) - m.position(v - 2);
        const float l = fuhgl::math::length(d);
        d = l > 1e-9f ? d / l : Vec3{0.f, -1.f, 0.f};
        m.tangent[v] = Vec4{d.x, d.y, d.z, 1.f};
    }
}

MeshStreams buildStreams(const BakeInput& in, int resolution, std::size_t lodIndex, unsigned threads) {
    procedural::SurfaceMasks surf = procedural::extractSurface(in.base.skel, in.base.anatomy, resolution);
    if (in.headResolution) {
        const int hr = in.headResolution(lodIndex);
        if (hr > 0 && !refineHeadRegion(surf, in.base.skel, in.base.anatomy, hr))
            std::fprintf(stderr, "character bake: head refinement skipped (LOD %zu, stitch topology)\n", lodIndex);
    }
    if (in.paint) in.paint(surf);
    MeshStreams m;
    const std::uint32_t n = static_cast<std::uint32_t>(surf.mesh.vertexCount());
    m.resize(n);
    m.indices = surf.mesh.indices;
    const anim::SkinWeights sw = procedural::computeSkinWeights(surf.mesh, in.base.skel,
                                                                0.35f * in.base.anatomy.skinBlendK);
    m.boundsMin = Vec3{1e9f, 1e9f, 1e9f};
    m.boundsMax = Vec3{-1e9f, -1e9f, -1e9f};
    for (std::uint32_t v = 0; v < n; ++v) {
        const float* f = &surf.mesh.vertices[static_cast<std::size_t>(v) * 11u];
        m.px[v] = f[0]; m.py[v] = f[1]; m.pz[v] = f[2];
        m.nx[v] = f[3]; m.ny[v] = f[4]; m.nz[v] = f[5];
        m.color[v] = packRgba8(f[6], f[7], f[8]);
        m.uv[v] = Vec2{f[9], f[10]};
        m.material[v] = v < surf.material.size() ? surf.material[v] : 0;
        // the few lid-opening eye vertices of the body surface lie under the dedicated
        // eyeball spheres (appended below): shade them as (non-scattering) skin
        if (m.material[v] == static_cast<std::uint8_t>(procedural::SurfaceMaterial::Eye))
            m.material[v] = static_cast<std::uint8_t>(procedural::SurfaceMaterial::Skin);
        m.skin[v] = toInfluence(sw, v);
        m.boundsMin = Vec3{std::fmin(m.boundsMin.x, f[0]), std::fmin(m.boundsMin.y, f[1]), std::fmin(m.boundsMin.z, f[2])};
        m.boundsMax = Vec3{std::fmax(m.boundsMax.x, f[0]), std::fmax(m.boundsMax.y, f[1]), std::fmax(m.boundsMax.z, f[2])};
    }
    // dedicated eyeball spheres (the body surface only has a handful of vertices in the lid
    // opening): radius 1.03 x the eye node, rigidly bound to the eye joint, spherical uv
    appendEyeballs(m, in.base.skel, resolution);
    if (in.hair) appendHair(m, in.hair(lodIndex), in.base.skel, 0.35f * in.base.anatomy.skinBlendK);
    if (in.lashes) {
        const std::uint32_t first = m.vertexCount;
        appendHair(m, in.lashes(lodIndex), in.base.skel, 0.35f * in.base.anatomy.skinBlendK);
        for (std::uint32_t v = first; v < m.vertexCount; ++v) m.color[v] &= 0x00FFFFFFu; // alpha 0 = lash
    }
    const std::uint32_t nAll = m.vertexCount;
    // surface terms: cavity (curvature), SDF cone AO, translucency (inward thickness),
    // roughness offset per region / face feature, wrinkle zone masks
    const Vec3 ext = surf.bmax - surf.bmin;
    const float voxel = std::fmax(ext.x, std::fmax(ext.y, ext.z)) / static_cast<float>(std::max(2, resolution - 1));
    const float scale = std::fmax(0.05f, std::fmax(ext.x, std::fmax(ext.y, ext.z)) / 1.8f);
    const procedural::AnatomyField field(in.base.skel, in.base.anatomy);
    parallelFor(nAll, threads, [&](std::uint32_t b, std::uint32_t e) {
        for (std::uint32_t v = b; v < e; ++v) {
            const Vec3 p = m.position(v), nn = m.normal(v);
            if (v < n) m.region[v] = regionOf(in.base.skel, p); // appended eyes/hair keep their region
            const float H = v < surf.curvature.size() ? surf.curvature[v] : 0.f;
            const float cavity = fuhgl::math::clamp(1.f + 3.f * H * voxel, 0.35f, 1.f);
            float occ = 0.f, wsum = 0.f;
            for (int i = 1; i <= 5; ++i) {
                const float d = 0.012f * scale * static_cast<float>(1 << (i - 1));
                const float f = field(p + nn * d);
                const float w = 1.f / static_cast<float>(i);
                occ += w * fuhgl::math::clamp((d - f) / d, 0.f, 1.f);
                wsum += w;
            }
            const float ao = fuhgl::math::clamp(1.f - 1.3f * occ / wsum, 0.f, 1.f);
            float thick = 0.045f * scale;
            for (int i = 1; i <= 9; ++i) {
                const float d = 0.005f * scale * static_cast<float>(i);
                if (field(p - nn * d) > 0.f) { thick = d; break; }
            }
            const float transl = m.region[v] == BodyRegion::Hair || m.region[v] == BodyRegion::Eye
                                     ? 0.f : 1.f - fuhgl::math::smoothstep(0.008f * scale, 0.04f * scale, thick);
            float rough = 0.5f;
            switch (m.region[v]) {
                case BodyRegion::Wound: rough = 0.2f; break;
                case BodyRegion::Eye: rough = 0.1f; break;
                case BodyRegion::Scalp: rough = 0.8f; break;
                case BodyRegion::Bone: rough = 0.45f; break;
                default: break;
            }
            float masks[8] = {0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
            if (in.face) {
                float fr = -1.f;
                in.face(p, nn, m.material[v], masks, fr);
                if (fr >= 0.f) rough = fr;
            }
            const auto pack4 = [](float a, float b2, float c, float d) {
                const auto q = [](float x) { return static_cast<std::uint32_t>(std::lround(fuhgl::math::clamp(x, 0.f, 1.f) * 255.f)); };
                return q(a) | (q(b2) << 8) | (q(c) << 16) | (q(d) << 24);
            };
            m.surface[v] = pack4(cavity, ao, transl, rough);
            m.wrinkleMask0[v] = pack4(masks[0], masks[1], masks[2], masks[3]);
            m.wrinkleMask1[v] = pack4(masks[4], masks[5], masks[6], masks[7]);
        }
    });
    computeTangents(m);
    hairTangents(m);
    return m;
}

// --- morph deltas -----------------------------------------------------------------------

/// @brief Appends one target's deltas (dense or sparse by coverage) to `d`.
void appendDeltas(MorphDeltas& d, const MeshStreams& base, const float* tx, const float* ty, const float* tz,
                  const float* tnx, const float* tny, const float* tnz, float eps, float denseCoverage) {
    const std::uint32_t n = base.vertexCount;
    std::vector<std::uint32_t> touched;
    touched.reserve(n);
    float maxDisp = 0.f;
    for (std::uint32_t v = 0; v < n; ++v) {
        const float dx = tx[v] - base.px[v], dy = ty[v] - base.py[v], dz = tz[v] - base.pz[v];
        const float dnx = tnx[v] - base.nx[v], dny = tny[v] - base.ny[v], dnz = tnz[v] - base.nz[v];
        const float dp = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float dn = std::sqrt(dnx * dnx + dny * dny + dnz * dnz);
        if (dp > eps || dn > 1e-3f) touched.push_back(v);
        maxDisp = std::fmax(maxDisp, dp);
    }
    MorphRange r;
    r.offset = static_cast<std::uint32_t>(d.vertex.size());
    r.maxDisplacement = maxDisp;
    const bool dense = n > 0 && static_cast<float>(touched.size()) > denseCoverage * static_cast<float>(n);
    r.storage = dense ? MorphStorage::Dense : MorphStorage::Sparse;
    const auto push = [&](std::uint32_t v, bool keep) {
        d.vertex.push_back(v);
        d.dpx.push_back(keep ? tx[v] - base.px[v] : 0.f);
        d.dpy.push_back(keep ? ty[v] - base.py[v] : 0.f);
        d.dpz.push_back(keep ? tz[v] - base.pz[v] : 0.f);
        d.dnx.push_back(keep ? tnx[v] - base.nx[v] : 0.f);
        d.dny.push_back(keep ? tny[v] - base.ny[v] : 0.f);
        d.dnz.push_back(keep ? tnz[v] - base.nz[v] : 0.f);
    };
    if (dense) {
        std::size_t k = 0;
        for (std::uint32_t v = 0; v < n; ++v) {
            const bool keep = k < touched.size() && touched[k] == v;
            if (keep) ++k;
            push(v, keep);
        }
        r.count = n;
    } else {
        for (std::uint32_t v : touched) push(v, true);
        r.count = static_cast<std::uint32_t>(touched.size());
    }
    d.ranges.push_back(r);
}

void appendEmptyRange(MorphDeltas& d) {
    MorphRange r;
    r.offset = static_cast<std::uint32_t>(d.vertex.size());
    d.ranges.push_back(r);
}

/// @brief Dense (per vertex) position deltas of target t (zeros where not stored).
void denseDelta(const MorphDeltas& d, std::size_t t, std::uint32_t n, std::vector<Vec3>& out) {
    out.assign(n, Vec3{0.f, 0.f, 0.f});
    if (t >= d.ranges.size()) return;
    const MorphRange& r = d.ranges[t];
    for (std::uint32_t k = r.offset; k < r.offset + r.count; ++k)
        out[d.vertex[k]] = Vec3{d.dpx[k], d.dpy[k], d.dpz[k]};
}

// --- clips ------------------------------------------------------------------------------

/// @brief Joint rotations for posed positions (bone shortest arc); the root takes its
/// rotation from the spine reference child ("neck" if present) so chest/torso vertices turn
/// with leans and lunges instead of shearing.
void solveRotations(const SkeletonData& sk, const std::vector<Vec3>& pos, int spineRef, std::vector<Quat>& rot) {
    const std::size_t n = sk.jointCount();
    rot.assign(n, Quat{});
    for (std::size_t i = 0; i < n; ++i) {
        const int c = sk.primaryChild[i];
        const int p = sk.parent[i];
        if (p < 0) {
            if (spineRef >= 0)
                rot[i] = shortestArc(sk.bindPos[static_cast<std::size_t>(spineRef)] - sk.bindPos[i],
                                     pos[static_cast<std::size_t>(spineRef)] - pos[i]);
        } else if (c >= 0) {
            rot[i] = shortestArc(sk.bindPos[static_cast<std::size_t>(c)] - sk.bindPos[i],
                                 pos[static_cast<std::size_t>(c)] - pos[i]);
        } else {
            rot[i] = rot[static_cast<std::size_t>(p)];
        }
    }
}

/// @brief Bakes a clip from a positional pose function (local TRS per joint, hemisphere-
/// continuous quaternions; a looping clip repeats its first key at the end).
CharacterClip bakeClip(const SkeletonData& sk, const std::string& name, float duration, int frames, bool loop,
                       float rootSpeed, int spineRef, const std::function<std::vector<Vec3>(float)>& poseAt) {
    CharacterClip cc;
    cc.loop = loop;
    cc.rootSpeed = rootSpeed;
    cc.clip.name = name;
    cc.clip.duration = duration;
    const std::size_t n = sk.jointCount();
    cc.clip.channels.resize(n);
    for (std::size_t i = 0; i < n; ++i) cc.clip.channels[i].nodeName = sk.names[i];
    frames = std::max(2, frames);
    std::vector<Quat> rot;
    for (int f = 0; f <= frames; ++f) {
        const float key = duration * static_cast<float>(f) / static_cast<float>(frames);
        const float t = loop ? duration * static_cast<float>(f % frames) / static_cast<float>(frames) : key;
        std::vector<Vec3> pos = poseAt(t);
        if (pos.size() > n) pos.resize(n); // poses list every node: the joints come first
        if (pos.size() != n) pos = sk.bindPos;
        solveRotations(sk, pos, spineRef, rot);
        for (std::size_t i = 0; i < n; ++i) {
            anim::TrsChannel& ch = cc.clip.channels[i];
            const int p = sk.parent[i];
            Vec3 lt = pos[i];
            Quat lr = rot[i];
            if (p >= 0) {
                const Quat ip = fuhgl::math::inverse(rot[static_cast<std::size_t>(p)]);
                lt = ip * (pos[i] - pos[static_cast<std::size_t>(p)]);
                lr = fuhgl::math::normalize(ip * rot[i]);
            }
            if (!ch.rotations.empty() && fuhgl::math::dot(ch.rotations.back(), lr) < 0.f) lr = lr * -1.f;
            ch.times.push_back(key);
            ch.translations.push_back(lt);
            ch.rotations.push_back(lr);
        }
    }
    return cc;
}

/// @brief Rotates the positions of a node subtree around `pivot`.
void rotateSubtreePositions(std::vector<Vec3>& pos, const std::vector<char>& mask, const Vec3& pivot, const Quat& q) {
    for (std::size_t i = 0; i < pos.size(); ++i)
        if (mask[i]) pos[i] = pivot + q * (pos[i] - pivot);
}

std::vector<CharacterClip> bakeClips(const BakeInput& in, const SkeletonData& sk, int frames) {
    std::vector<CharacterClip> clips;
    const Skeleton& rest = in.base.skel;
    const Skeleton& posed = in.hasPosture ? in.posture : rest;
    const int spineRef = findNode(rest, "neck");
    const procedural::Gait& g = in.gait;
    const float walkSpeed = 2.f * g.strideLength * g.cycleHz;
    const int head = findNode(rest, "head");
    const int neck = spineRef;
    const std::vector<char> headMask = subtreeMask(posed, head);

    // idle: planted feet, breathing, slow sway; zombies loll the head and keep swaying
    procedural::Gait idle = g;
    idle.strideLength = 0.f;
    idle.liftHeight = 0.f;
    idle.cycleHz = 0.25f;
    idle.breathHz = 0.25f;
    idle.breathAmp = in.zombie ? 0.f : std::fmax(g.breathAmp, 0.02f);
    idle.spineWaveAmp = in.zombie ? 2.5f * std::fmax(g.spineWaveAmp, 0.01f) : 0.5f * g.spineWaveAmp;
    idle.armSwing = 0.03f;
    const float idleDur = 1.f / idle.cycleHz;
    clips.push_back(bakeClip(sk, "idle", idleDur, frames, true, 0.f, spineRef, [&](float t) {
        std::vector<Vec3> p = procedural::creatureGaitPose(posed, idle, t, {});
        if (in.zombie && head >= 0 && neck >= 0 && p.size() == headMask.size()) {
            const float ph = fuhgl::math::kPi * 2.f * t / idleDur;
            const Quat roll = fuhgl::math::fromAxisAngle(0.16f * std::sin(ph), Vec3{0.f, 0.f, 1.f}) *
                              fuhgl::math::fromAxisAngle(0.08f * std::sin(2.f * ph + 0.7f), Vec3{1.f, 0.f, 0.f});
            rotateSubtreePositions(p, headMask, p[static_cast<std::size_t>(neck)], roll);
        }
        return p;
    }));

    // walk (zombies: the shambling, limping gait from zombifyGait)
    clips.push_back(bakeClip(sk, "walk", 1.f / std::fmax(1e-3f, g.cycleHz), frames, true, walkSpeed, spineRef,
                             [&](float t) { return procedural::creatureGaitPose(posed, g, t, {}); }));

    if (!in.zombie) {
        procedural::Gait run = g;
        run.cycleHz = 1.7f * g.cycleHz;
        run.strideLength = 1.6f * g.strideLength;
        run.liftHeight = 1.8f * g.liftHeight;
        run.armSwing = 1.5f * g.armSwing;
        run.spineWaveAmp = 1.4f * g.spineWaveAmp;
        clips.push_back(bakeClip(sk, "run", 1.f / std::fmax(1e-3f, run.cycleHz), frames, true,
                                 2.f * run.strideLength * run.cycleHz, spineRef,
                                 [&](float t) { return procedural::creatureGaitPose(posed, run, t, {}); }));
        return clips;
    }

    // attack (zombies, one shot): humans lean in from the pelvis and reach with both arms;
    // creatures dip the head forward/down for a bite
    const float dur = 1.2f;
    const int pelvis = findNode(rest, "pelvis");
    const std::vector<char> pelvisMask = subtreeMask(posed, pelvis);
    std::vector<int> shoulders;
    for (std::size_t i = 0; i < posed.nodes.size(); ++i) {
        const procedural::SkeletonNode& nd = posed.nodes[i];
        if (nd.part == BodyPart::ArmUpper && (nd.parent < 0 || posed.nodes[static_cast<std::size_t>(nd.parent)].part != BodyPart::ArmUpper))
            shoulders.push_back(static_cast<int>(i));
    }
    std::vector<std::vector<char>> armMasks;
    for (int s : shoulders) armMasks.push_back(subtreeMask(posed, s));
    const std::vector<char> neckMask = subtreeMask(posed, neck);
    clips.push_back(bakeClip(sk, "attack", dur, frames, false, 0.f, spineRef, [&](float t) {
        std::vector<Vec3> p(posed.nodes.size());
        for (std::size_t i = 0; i < p.size(); ++i) p[i] = posed.worldPos(static_cast<int>(i));
        const float e = t < 0.35f * dur ? fuhgl::math::smoothstep(0.f, 0.35f * dur, t)
                                        : fuhgl::math::smoothstep(dur, 0.55f * dur, t);
        if (pelvis >= 0 && !shoulders.empty()) {
            std::vector<char> upper(p.size(), 0);
            for (std::size_t i = 0; i < p.size(); ++i) upper[i] = pelvisMask[i] ? 0 : 1;
            const Vec3 pv = p[static_cast<std::size_t>(pelvis)];
            rotateSubtreePositions(p, upper, pv, fuhgl::math::fromAxisAngle(0.38f * e, Vec3{1.f, 0.f, 0.f}));
            for (std::size_t k = 0; k < shoulders.size(); ++k) {
                const Vec3 sp = p[static_cast<std::size_t>(shoulders[k])];
                rotateSubtreePositions(p, armMasks[k], sp, fuhgl::math::fromAxisAngle(-0.45f * e, Vec3{1.f, 0.f, 0.f}));
            }
        } else if (neck >= 0) {
            const Vec3 np = p[static_cast<std::size_t>(neck)];
            rotateSubtreePositions(p, neckMask, np, fuhgl::math::fromAxisAngle(0.5f * e, Vec3{1.f, 0.f, 0.f}));
        }
        return p;
    }));
    return clips;
}

// --- materials --------------------------------------------------------------------------

std::uint8_t mipsFor(std::uint32_t size) {
    std::uint8_t m = 1;
    while (size > 1) { size >>= 1; ++m; }
    return m;
}

void addTexture(CharacterMaterials& mat, const std::string& key, MaterialSlot slot, TextureFormat fmt,
                std::uint32_t size, float tiling) {
    static const char* const kSlotNames[] = {"albedo", "normal", "rough_cavity_ao", "detail_normal",
                                             "wrinkle_normal", "wrinkle_mask0", "wrinkle_mask1",
                                             "iris_albedo", "iris_height"};
    TextureDesc t;
    t.slot = slot;
    t.format = fmt;
    t.width = t.height = std::max<std::uint32_t>(4u, size);
    t.mipCount = mipsFor(t.width);
    t.tiling = tiling;
    t.streamingKey = key + "/" + kSlotNames[static_cast<int>(slot)];
    mat.textures.push_back(t);
}

void addBaseTextures(CharacterMaterials& mat, const std::string& key, std::uint32_t size, bool face, bool eyes,
                     float detailTiling) {
    addTexture(mat, key, MaterialSlot::DetailNormal, TextureFormat::BC5, size, detailTiling);
    if (face) addTexture(mat, key, MaterialSlot::WrinkleNormal, TextureFormat::BC5, size, 1.f);
    if (!eyes) return;
    addTexture(mat, key, MaterialSlot::IrisAlbedo, TextureFormat::BC7_sRGB, size, 1.f);
    addTexture(mat, key, MaterialSlot::IrisHeight, TextureFormat::BC4, std::max(64u, size / 2u), 1.f);
}

std::uint32_t lodFeatures(float minDistance) {
    std::uint32_t f = 0;
    if (minDistance < 10.f) f |= LodSsss | LodDetailNormals | LodWrinkles | LodEyePom;
    if (minDistance < 25.f) f |= LodDualLobe | LodExpressions | LodPsd;
    if (minDistance < 60.f) f |= LodDqs;
    return f;
}

// --- pose-space correctives -------------------------------------------------------------

/// @brief One corrective pose: a local rotation of one joint (+ optional biceps bulge).
struct DriverDef {
    std::string name;
    int joint = -1;
    Quat rotation;
    bool biceps = false;
};

std::vector<DriverDef> defineDrivers(const SkeletonData& sk, CharacterKind kind) {
    std::vector<DriverDef> out;
    const auto add = [&](const std::string& name, int j, const Vec3& axisIn, float angle, bool biceps) {
        if (j < 0 || sk.primaryChild[static_cast<std::size_t>(j)] < 0) return;
        const float al = fuhgl::math::length(axisIn);
        if (al < 1e-6f) return;
        DriverDef d;
        d.name = name;
        d.joint = j;
        d.rotation = fuhgl::math::fromAxisAngle(angle, axisIn / al);
        d.biceps = biceps;
        out.push_back(d);
    };
    const auto boneDir = [&](int j) {
        return fuhgl::math::normalize(sk.bindLocal[static_cast<std::size_t>(sk.primaryChild[static_cast<std::size_t>(j)])]);
    };
    if (kind == CharacterKind::Human) {
        const Vec3 fwd{0.f, 0.f, 1.f};
        for (const char* sd : {"L", "R"}) {
            const std::string s = sd;
            const int elbow = sk.find("elbow" + s), knee = sk.find("knee" + s);
            const int shoulder = sk.find("shoulder" + s), hip = sk.find("hip" + s);
            if (elbow >= 0 && sk.primaryChild[static_cast<std::size_t>(elbow)] >= 0)
                add("elbow" + s + "_flex", elbow, fuhgl::math::cross(boneDir(elbow), fwd), 1.75f, true);
            if (knee >= 0 && sk.primaryChild[static_cast<std::size_t>(knee)] >= 0)
                add("knee" + s + "_flex", knee, fuhgl::math::cross(boneDir(knee), fwd * -1.f), 1.9f, false);
            if (shoulder >= 0 && sk.primaryChild[static_cast<std::size_t>(shoulder)] >= 0) {
                const float sx = sk.bindPos[static_cast<std::size_t>(shoulder)].x < sk.bindPos[0].x ? -1.f : 1.f;
                add("shoulder" + s + "_flex", shoulder, fuhgl::math::cross(boneDir(shoulder), fwd), 1.5f, false);
                add("shoulder" + s + "_abduct", shoulder, fuhgl::math::cross(boneDir(shoulder), Vec3{sx, 0.f, 0.f}), 1.4f, false);
            }
            if (hip >= 0 && sk.primaryChild[static_cast<std::size_t>(hip)] >= 0)
                add("hip" + s + "_flex", hip, fuhgl::math::cross(boneDir(hip), fwd), 1.4f, false);
        }
        return out;
    }
    for (std::size_t j = 0; j < sk.jointCount(); ++j) { // creatures: every knee/elbow bends further
        if (sk.part[j] != BodyPart::LegLower || sk.primaryChild[j] < 0 || sk.parent[j] < 0) continue;
        const Vec3 u = sk.bindLocal[j], a = sk.bindLocal[static_cast<std::size_t>(sk.primaryChild[j])];
        Vec3 axis = fuhgl::math::cross(u, a);
        if (fuhgl::math::length(axis) < 1e-3f * fuhgl::math::length(u) * fuhgl::math::length(a))
            axis = fuhgl::math::cross(a, Vec3{0.f, 0.f, -1.f});
        add(sk.names[j] + "_flex", static_cast<int>(j), axis, 1.1f, false);
    }
    return out;
}

/// @brief PoseDriver of a definition (bind direction -> sculpted direction, parent frame).
PoseDriver makeDriver(const SkeletonData& sk, const DriverDef& d, std::uint16_t target) {
    PoseDriver pd;
    pd.name = d.name;
    pd.joint = static_cast<std::int16_t>(d.joint);
    pd.target = target;
    pd.localRotation = d.rotation;
    const Vec3 rest = fuhgl::math::normalize(sk.bindLocal[static_cast<std::size_t>(sk.primaryChild[static_cast<std::size_t>(d.joint)])]);
    pd.poseDir = fuhgl::math::normalize(d.rotation * rest);
    pd.dotStart = fuhgl::math::dot(rest, pd.poseDir);
    pd.dotFull = 1.f;
    return pd;
}

/// @brief Bakes one corrective on a LOD: DQS-skin the bind mesh into the driver pose,
/// Newton-project the region around the joint onto the posed anatomy SDF (volume-preserving
/// ground truth), rotate the difference back into rest space (inverse of the per-vertex
/// dual quaternion), add the biceps bulge for elbow flexion. Writes rest-space target
/// positions + normals into `out`.
void bakeCorrective(const MeshStreams& m, const SkeletonData& sk, const Skeleton& baseSkel, const Anatomy& an,
                    const PoseDriver& pd, bool biceps, int iterations, unsigned threads, MorphedMesh& out) {
    const std::uint32_t n = m.vertexCount;
    out.resize(n);
    JointPose pose;
    driverPose(sk, pd, 1.f, pose);
    std::vector<fuhgl::math::Mat4> mats;
    std::vector<DualQuat> dqs;
    skinningPalette(sk, pose, mats, &dqs);
    const Skeleton posed = procedural::applyPose(baseSkel, pose.pos);
    const procedural::AnatomyField field(posed, an);
    const float kb = std::fmax(1e-4f, an.skinBlendK);
    const float h = std::fmax(1e-4f, 0.05f * kb);
    const float maxStep = std::fmax(0.5f * kb, 4.f * h);
    const std::size_t j = static_cast<std::size_t>(pd.joint);
    const int par = sk.parent[j], child = sk.primaryChild[j];
    const Vec3 jp = sk.bindPos[j];
    const float r = std::fmax(1e-3f, baseSkel.nodes[j].radius);
    const Vec3 shoulderPos = par >= 0 ? sk.bindPos[static_cast<std::size_t>(par)] : jp;
    const float armR = par >= 0 ? baseSkel.nodes[static_cast<std::size_t>(par)].radius : r;
    std::vector<Vec3> delta(n, Vec3{0.f, 0.f, 0.f});
    parallelFor(n, threads, [&](std::uint32_t b, std::uint32_t e) {
        for (std::uint32_t v = b; v < e; ++v) {
            if (m.region[v] == BodyRegion::Hair) continue;
            const SkinInfluence& s = m.skin[v];
            float wChain = 0.f, wParent = 0.f;
            for (int k = 0; k < 4; ++k) {
                const int jj = s.joint[static_cast<std::size_t>(k)];
                if (jj == pd.joint || jj == par || jj == child) wChain += s.weightF(k);
                if (jj == par) wParent += s.weightF(k);
            }
            if (wChain < 0.05f) continue;
            const Vec3 p0 = m.position(v);
            const float mask = fuhgl::math::smoothstep(3.5f * r, 1.8f * r, fuhgl::math::length(p0 - jp)) *
                               fuhgl::math::smoothstep(0.05f, 0.3f, wChain);
            Vec3 d{0.f, 0.f, 0.f};
            if (mask > 0.f) {
                const DualQuat bq = blendDualQuat(s, dqs);
                const Vec3 sp = bq.transformPoint(p0);
                Vec3 p = sp;
                for (int it = 0; it < iterations; ++it) {
                    const float f = field(p);
                    if (std::fabs(f) < 1e-5f) break;
                    const Vec3 g = field.gradient(p, h);
                    const float g2 = fuhgl::math::dot(g, g);
                    if (g2 < 1e-12f) break;
                    Vec3 step = g * (f / g2);
                    const float sl = fuhgl::math::length(step);
                    if (sl > maxStep) step = step * (maxStep / sl);
                    p -= step;
                }
                d = (fuhgl::math::conjugate(bq.real) * (p - sp)) * mask;
            }
            if (biceps && wParent > 0.3f) { // muscle bulge on the front of the upper arm
                const Vec3 ax = jp - shoulderPos;
                const float L2 = std::fmax(1e-8f, fuhgl::math::dot(ax, ax));
                const float t = fuhgl::math::dot(p0 - shoulderPos, ax) / L2;
                const float bump = fuhgl::math::smoothstep(0.15f, 0.5f, t) * fuhgl::math::smoothstep(0.95f, 0.6f, t);
                const float front = std::fmax(0.f, m.nz[v]);
                d += m.normal(v) * (0.22f * armR * bump * std::pow(front, 1.5f) * wParent);
            }
            delta[v] = d;
        }
    });
    for (std::uint32_t v = 0; v < n; ++v) {
        out.px[v] = m.px[v] + delta[v].x;
        out.py[v] = m.py[v] + delta[v].y;
        out.pz[v] = m.pz[v] + delta[v].z;
    }
}

// --- human face: wrinkle zones, lips, eye geometry ---------------------------------------

/// @brief Wrinkle zone masks (ellipsoids/capsules around skeleton landmarks), glossy lips,
/// eyeball geometry for the eye shader and crease directions per zone.
void setupHumanFace(BakeInput& in) {
    const Skeleton& s = in.base.skel;
    const int head = findNode(s, "head"), browL = findNode(s, "browL"), browR = findNode(s, "browR");
    const int eyeL = findNode(s, "eyeL"), eyeR = findNode(s, "eyeR");
    const int lipU = findNode(s, "lipUpper"), lipL = findNode(s, "lipLower");
    const int alaL = findNode(s, "alaL"), alaR = findNode(s, "alaR"), chin = findNode(s, "chin");
    if (head < 0 || browL < 0 || browR < 0 || eyeL < 0 || eyeR < 0 || lipU < 0 || lipL < 0 || alaL < 0 || alaR < 0 || chin < 0)
        return;
    const Vec3 hc = s.worldPos(head);
    const float hh = 2.f * s.nodes[static_cast<std::size_t>(head)].radius;
    const Vec3 bm = (s.worldPos(browL) + s.worldPos(browR)) * 0.5f;
    const Vec3 mouth = (s.worldPos(lipU) + s.worldPos(lipL)) * 0.5f;
    const Vec3 eL = s.worldPos(eyeL), eR = s.worldPos(eyeR);
    const float er = s.nodes[static_cast<std::size_t>(eyeL)].radius;

    EyeMaterial& eye = in.materials.eye;
    eye.centerL = eL;
    eye.centerR = eR;
    eye.eyeRadius = er;
    SkinMaterial& sk = in.materials.skin;
    sk.headCenter = hc;
    sk.wrinkleTiling = 9.f / hh; // ~4-5 creases across the forehead
    // nasolabial folds run from the nose wing down/out to the mouth corner
    Vec3 nlL[2], nlR[2];
    nlL[0] = s.worldPos(alaL) + Vec3{-0.02f * hh, -0.01f * hh, 0.f};
    nlL[1] = Vec3{mouth.x - 0.12f * hh, mouth.y - 0.01f * hh, mouth.z - 0.03f * hh};
    nlR[0] = s.worldPos(alaR) + Vec3{0.02f * hh, -0.01f * hh, 0.f};
    nlR[1] = Vec3{mouth.x + 0.12f * hh, mouth.y - 0.01f * hh, mouth.z - 0.03f * hh};
    sk.wrinkleAngle = {0.f, 1.5708f,
                       std::atan2(nlL[1].y - nlL[0].y, nlL[1].x - nlL[0].x),
                       std::atan2(nlR[1].y - nlR[0].y, nlR[1].x - nlR[0].x),
                       0.45f, -0.45f, 0.f, 0.f};
    const Vec3 chinC = s.worldPos(chin) + Vec3{0.f, -0.02f * hh, 0.f};
    const std::uint8_t eyeMat = static_cast<std::uint8_t>(procedural::SurfaceMaterial::Eye);
    const auto ell = [](const Vec3& p, const Vec3& c, const Vec3& r) {
        const Vec3 d{(p.x - c.x) / r.x, (p.y - c.y) / r.y, (p.z - c.z) / r.z};
        return fuhgl::math::smoothstep(1.f, 0.35f, fuhgl::math::length(d));
    };
    const auto capsule = [](const Vec3& p, const Vec3& a, const Vec3& b, float r) {
        const Vec3 ab = b - a;
        const float t = fuhgl::math::clamp(fuhgl::math::dot(p - a, ab) / fuhgl::math::dot(ab, ab), 0.f, 1.f);
        return fuhgl::math::smoothstep(r, 0.3f * r, fuhgl::math::length(p - (a + ab * t)));
    };
    const Vec3 lipC = mouth;
    in.face = [=](const Vec3& p, const Vec3& n, std::uint8_t mat, float m[8], float& rough) {
        if (mat == eyeMat || mat == static_cast<std::uint8_t>(procedural::SurfaceMaterial::Hair)) return;
        const float front = fuhgl::math::smoothstep(-0.1f, 0.35f, n.z);
        const float side = fuhgl::math::smoothstep(-0.35f, 0.1f, n.z);
        m[0] = front * ell(p, bm + Vec3{0.f, 0.12f * hh, -0.02f * hh}, Vec3{0.22f, 0.075f, 0.25f} * hh);
        m[1] = front * ell(p, bm + Vec3{0.f, -0.005f * hh, 0.f}, Vec3{0.045f, 0.055f, 0.2f} * hh);
        m[2] = front * capsule(p, nlL[0], nlL[1], 0.035f * hh);
        m[3] = front * capsule(p, nlR[0], nlR[1], 0.035f * hh);
        // crow's feet: lateral to the outer eye corner, deep in z so the zone reaches the
        // skin whatever the socket depth
        m[4] = side * ell(p, eL + Vec3{-2.0f * er, -0.2f * er, -1.0f * er}, Vec3{1.1f * er, 1.5f * er, 3.f * er});
        m[5] = side * ell(p, eR + Vec3{2.0f * er, -0.2f * er, -1.0f * er}, Vec3{1.1f * er, 1.5f * er, 3.f * er});
        m[6] = front * ell(p, chinC, Vec3{0.12f, 0.06f, 0.2f} * hh);
        // moist lid margins / waterline right at the eyeball
        const float dEyeS = std::fmin(fuhgl::math::length(p - eL), fuhgl::math::length(p - eR)) - 1.08f * er;
        if (dEyeS < 0.25f * er) rough = 0.12f + 0.38f * fuhgl::math::smoothstep(0.f, 0.25f * er, dEyeS);
        // lips: glossier (thin, moist)
        const float lip = ell(p, lipC, Vec3{0.11f, 0.045f, 0.12f} * hh) * front;
        if (lip > 0.f) rough = 0.5f - 0.25f * lip;
    };
}

// --- eyelashes ------------------------------------------------------------------------------

/// @brief Eyelash ribbons along the fissure margins: ~30 long lashes on the upper lid curving
/// up and out (longest at the outer third), ~16 short ones on the lower lid; each lash is a
/// tapered 5-point ribbon rooted on the lid margin just in front of the eyeball.
fuhgl::render::MeshData makeLashes(const Skeleton& s, const Vec3& color, unsigned seed) {
    fuhgl::render::MeshData md;
    for (const char* suf : {"L", "R"}) {
        const int fi = findNode(s, std::string("fissure") + suf), ei = findNode(s, std::string("eye") + suf);
        if (fi < 0 || ei < 0) continue;
        const Vec3 F = s.worldPos(fi), E = s.worldPos(ei);
        const procedural::SkeletonNode& fn = s.nodes[static_cast<std::size_t>(fi)];
        const Vec3 R = fn.ellipsoid * fn.radius;
        const float er = s.nodes[static_cast<std::size_t>(ei)].radius;
        const float lateral = F.x < 0.f ? -1.f : 1.f;
        for (int lid = 0; lid < 2; ++lid) {
            const bool upper = lid == 0;
            const int n = upper ? 30 : 16;
            for (int i = 0; i < n; ++i) {
                const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
                const float t = -0.92f + 1.84f * u; // across the fissure (inner -> outer)
                const float jitter = pd::hash01(seed, 900u + static_cast<unsigned>(lid * 64 + i) + (lateral > 0.f ? 400u : 0u));
                const float x = F.x + lateral * R.x * 0.95f * t;
                const float yy = R.y * std::sqrt(std::fmax(0.f, 1.f - t * t)) * 0.92f;
                const float y = F.y + (upper ? yy : -yy);
                const float rr = 1.1f * er;
                const float dz2 = rr * rr - (x - E.x) * (x - E.x) - (y - E.y) * (y - E.y);
                if (dz2 <= 0.f) continue;
                const Vec3 root{x, y, E.z + std::sqrt(dz2)};
                const Vec3 out = fuhgl::math::normalize(root - E);
                const Vec3 up{0.f, upper ? 1.f : -1.f, 0.f};
                const float outerBias = fuhgl::math::smoothstep(-0.3f, 0.7f, t);
                const float len = 0.62f * er * (upper ? (0.55f + 0.45f * outerBias) * (1.f - 0.35f * t * t) : 0.32f + 0.1f * outerBias) *
                                  (0.85f + 0.3f * jitter);
                const Vec3 dir = fuhgl::math::normalize(out * 0.9f + up * 0.22f + Vec3{lateral * 0.25f * t, 0.f, 0.f});
                const float width = er * (upper ? 0.05f : 0.035f);
                const auto base = static_cast<unsigned int>(md.vertexCount());
                const int segs = 4;
                for (int k = 0; k <= segs; ++k) {
                    const float sk = static_cast<float>(k) / segs;
                    // curl: the lash bends toward `up` along its length
                    const Vec3 p = root + dir * (sk * len) + up * (0.35f * sk * sk * len);
                    const Vec3 side = fuhgl::math::normalize(fuhgl::math::cross(dir, out));
                    for (int e = 0; e < 2; ++e) {
                        const Vec3 v = p + side * ((e == 0 ? -0.5f : 0.5f) * width);
                        md.vertices.insert(md.vertices.end(), {v.x, v.y, v.z, out.x, out.y, out.z, color.x, color.y,
                                                               color.z, static_cast<float>(e), sk});
                    }
                }
                for (int k = 0; k < segs; ++k) {
                    const unsigned int a = base + static_cast<unsigned int>(2 * k);
                    md.indices.insert(md.indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2, a, a + 2, a + 1, a + 1, a + 2, a + 3});
                }
            }
        }
    }
    return md;
}

// --- generic bake -----------------------------------------------------------------------

CharacterAsset bakeGeneric(const BakeInput& in, const CharacterBakeOptions& opt) {
    CharacterAsset a;
    a.kind = in.kind;
    a.zombie = in.zombie;
    a.name = in.name;
    a.seed = in.seed;
    a.skeleton = skeletonFromProcedural(in.base.skel);
    a.materials = in.materials;
    for (const ShapeVariant& v : in.variants) a.morphTargets.push_back(v.info);
    for (const AnalyticVariant& v : in.analytic) a.morphTargets.push_back(v.info);
    std::vector<DriverDef> drivers;
    if (opt.correctives) drivers = defineDrivers(a.skeleton, in.kind);
    for (const DriverDef& d : drivers) {
        MorphTargetInfo info;
        info.name = d.name;
        info.category = MorphCategory::Corrective;
        a.poseDrivers.push_back(makeDriver(a.skeleton, d, static_cast<std::uint16_t>(a.morphTargets.size())));
        a.morphTargets.push_back(info);
    }

    const std::size_t nl = opt.lodResolutions.size();
    float prevDist = 0.f;
    for (std::size_t li = 0; li < nl; ++li) {
        CharacterLod lod;
        lod.maxDistance = li < opt.lodDistances.size() ? opt.lodDistances[li] : 1e9f;
        lod.features = lodFeatures(prevDist);
        prevDist = lod.maxDistance;
        lod.mesh = buildStreams(in, opt.lodResolutions[li], li, opt.threads);
        const MeshStreams& m = lod.mesh;
        MorphedMesh tgt;
        for (const ShapeVariant& v : in.variants) {
            transferToShape(m, in.base.skel, v.shape.skel, v.shape.anatomy, opt.projectionIterations, opt.threads, tgt);
            rigidEyeballs(m, in.base.skel, v.shape.skel, tgt);
            appendDeltas(lod.morphs, m, tgt.px.data(), tgt.py.data(), tgt.pz.data(), tgt.nx.data(), tgt.ny.data(),
                         tgt.nz.data(), opt.deltaEpsilon, opt.denseCoverage);
        }
        // analytic expressions: displaced positions, normals = mesh normals of the displaced
        // surface rebased on the bind normals (unaffected vertices get exactly zero delta)
        FloatStream bnx, bny, bnz;
        if (!in.analytic.empty() && (lod.features & LodExpressions))
            computeVertexNormals(m, m.px.data(), m.py.data(), m.pz.data(), bnx, bny, bnz);
        for (const AnalyticVariant& v : in.analytic) {
            if (!(lod.features & LodExpressions)) {
                appendEmptyRange(lod.morphs);
                continue;
            }
            tgt.resize(m.vertexCount);
            for (std::uint32_t i = 0; i < m.vertexCount; ++i) {
                const bool scalpHair = m.region[i] == BodyRegion::Hair && (m.color[i] >> 24) != 0u;
                const Vec3 d = scalpHair ? Vec3{0.f, 0.f, 0.f}
                                         : v.displacement(m.position(i), m.material[i] == static_cast<std::uint8_t>(
                                                                              procedural::SurfaceMaterial::Hair)
                                                                              ? std::uint8_t{0}
                                                                              : m.material[i]);
                tgt.px[i] = m.px[i] + d.x; tgt.py[i] = m.py[i] + d.y; tgt.pz[i] = m.pz[i] + d.z;
            }
            FloatStream enx, eny, enz;
            computeVertexNormals(m, tgt.px.data(), tgt.py.data(), tgt.pz.data(), enx, eny, enz);
            for (std::uint32_t i = 0; i < m.vertexCount; ++i) {
                Vec3 nn = m.normal(i) + Vec3{enx[i] - bnx[i], eny[i] - bny[i], enz[i] - bnz[i]};
                const float l = fuhgl::math::length(nn);
                nn = l > 1e-8f ? nn / l : m.normal(i);
                tgt.nx[i] = nn.x; tgt.ny[i] = nn.y; tgt.nz[i] = nn.z;
            }
            appendDeltas(lod.morphs, m, tgt.px.data(), tgt.py.data(), tgt.pz.data(), tgt.nx.data(), tgt.ny.data(),
                         tgt.nz.data(), opt.deltaEpsilon, opt.denseCoverage);
        }
        // pose-space correctives (only LODs that run PSD)
        for (std::size_t di = 0; di < drivers.size(); ++di) {
            if (!(lod.features & LodPsd)) {
                appendEmptyRange(lod.morphs);
                continue;
            }
            bakeCorrective(m, a.skeleton, in.base.skel, in.base.anatomy, a.poseDrivers[di], drivers[di].biceps,
                           opt.projectionIterations, opt.threads, tgt);
            FloatStream cbx, cby, cbz, cnx, cny, cnz;
            computeVertexNormals(m, m.px.data(), m.py.data(), m.pz.data(), cbx, cby, cbz);
            computeVertexNormals(m, tgt.px.data(), tgt.py.data(), tgt.pz.data(), cnx, cny, cnz);
            for (std::uint32_t i = 0; i < m.vertexCount; ++i) {
                const bool moved = tgt.px[i] != m.px[i] || tgt.py[i] != m.py[i] || tgt.pz[i] != m.pz[i];
                Vec3 nn = m.normal(i);
                if (moved || cnx[i] != cbx[i] || cny[i] != cby[i] || cnz[i] != cbz[i]) {
                    nn = nn + Vec3{cnx[i] - cbx[i], cny[i] - cby[i], cnz[i] - cbz[i]};
                    const float l = fuhgl::math::length(nn);
                    nn = l > 1e-8f ? nn / l : m.normal(i);
                }
                tgt.nx[i] = nn.x; tgt.ny[i] = nn.y; tgt.nz[i] = nn.z;
            }
            appendDeltas(lod.morphs, m, tgt.px.data(), tgt.py.data(), tgt.pz.data(), tgt.nx.data(), tgt.ny.data(),
                         tgt.nz.data(), opt.deltaEpsilon, opt.denseCoverage);
        }
        a.lods.push_back(std::move(lod));
    }

    // joint regressor on LOD0 + per-target joint deltas (linear retargeting shortcut)
    if (!a.lods.empty()) {
        const CharacterLod& l0 = a.lods.front();
        a.regressor = buildJointRegressor(l0.mesh, a.skeleton, opt.regressorClusterSize);
        const std::size_t nj = a.skeleton.jointCount();
        a.jointDeltas.assign(a.morphTargets.size() * nj, Vec3{0.f, 0.f, 0.f});
        std::vector<Vec3> dd;
        for (std::size_t t = 0; t < a.morphTargets.size(); ++t) {
            denseDelta(l0.morphs, t, l0.mesh.vertexCount, dd);
            for (std::size_t j = 0; j < nj; ++j) {
                Vec3 s{0.f, 0.f, 0.f};
                for (std::uint32_t k = a.regressor.offset[j]; k < a.regressor.offset[j + 1]; ++k)
                    s += dd[a.regressor.vertex[k]] * a.regressor.weight[k];
                a.jointDeltas[t * nj + j] = s;
            }
        }
        // correctives deform the skin only, never the skeleton
        for (const PoseDriver& d : a.poseDrivers)
            for (std::size_t j = 0; j < nj; ++j) a.jointDeltas[static_cast<std::size_t>(d.target) * nj + j] = Vec3{0.f, 0.f, 0.f};
    }
    a.clips = bakeClips(in, a.skeleton, opt.clipFrames);
    return a;
}

// --- human expressions ------------------------------------------------------------------

std::vector<AnalyticVariant> humanExpressions(const Skeleton& s, bool zombie) {
    std::vector<AnalyticVariant> out;
    const int head = findNode(s, "head");
    const int lipU = findNode(s, "lipUpper"), lipL = findNode(s, "lipLower");
    const int browL = findNode(s, "browL"), browR = findNode(s, "browR");
    const int cheekL = findNode(s, "cheekL"), cheekR = findNode(s, "cheekR");
    const int eyeL = findNode(s, "eyeL"), eyeR = findNode(s, "eyeR");
    if (head < 0 || lipU < 0 || lipL < 0 || browL < 0 || browR < 0 || eyeL < 0 || eyeR < 0 || cheekL < 0 || cheekR < 0)
        return out;
    const Vec3 hc = s.worldPos(head);
    const float hh = 2.f * s.nodes[static_cast<std::size_t>(head)].radius;
    const Vec3 mouth = (s.worldPos(lipU) + s.worldPos(lipL)) * 0.5f;
    const float lipZ = s.worldPos(lipU).z;
    const auto info = [](const char* n, WrinkleChannel wc, float maxW) {
        MorphTargetInfo i;
        i.name = n;
        i.category = MorphCategory::Expression;
        i.maxWeight = maxW;
        i.wrinkleChannel = static_cast<std::int8_t>(wc);
        return i;
    };
    const std::uint8_t eyeMat = static_cast<std::uint8_t>(procedural::SurfaceMaterial::Eye);

    // jaw open: rotation about the jaw hinge (below the ears) of the region under the mouth
    // line, fading out toward the neck and the back of the head
    const int jawHinge = findNode(s, "jawHinge");
    const Vec3 hinge = jawHinge >= 0 ? s.worldPos(jawHinge) : hc + Vec3{0.f, -0.06f, -0.06f} * hh;
    const float jawAngle = zombie ? 0.32f : 0.22f;
    out.push_back({info("JawOpen", WrinkleChannel::ChinNeck, 1.f), [=](const Vec3& p, std::uint8_t mat) {
        if (mat == eyeMat) return Vec3{0.f, 0.f, 0.f};
        const Vec3 q = (p - hc) / hh;
        const float my = (mouth.y - hc.y) / hh;
        const float w = fuhgl::math::smoothstep(my + 0.012f, my - 0.022f, q.y) *
                        fuhgl::math::smoothstep(-0.78f, -0.46f, q.y) *
                        fuhgl::math::smoothstep(-0.25f, 0.02f, q.z) *
                        fuhgl::math::smoothstep(0.44f, 0.30f, std::fabs(q.x));
        if (w <= 0.f) return Vec3{0.f, 0.f, 0.f};
        return (hinge + rotateAroundX(p - hinge, jawAngle) - p) * w;
    }});
    // smile: lip corners up/out/back + cheek raise (nasolabial fold wrinkles)
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const Vec3 corner{hc.x + sx * 0.10f * hh, mouth.y, lipZ - 0.03f * hh};
        const Vec3 cheek = s.worldPos(sd == 0 ? cheekL : cheekR);
        out.push_back({info(sd == 0 ? "SmileL" : "SmileR", sd == 0 ? WrinkleChannel::NasolabialL : WrinkleChannel::NasolabialR, 1.f),
                       [=](const Vec3& p, std::uint8_t mat) {
                           if (mat == eyeMat) return Vec3{0.f, 0.f, 0.f};
                           return Vec3{sx * 0.010f, 0.016f, -0.010f} * hh * gauss(p - corner, 0.075f * hh) +
                                  Vec3{0.f, 0.010f, 0.005f} * hh * gauss(p - cheek, 0.075f * hh);
                       }});
    }
    // frown (corrugator): brows down and together, glabella bunches up
    const Vec3 bl = s.worldPos(browL), br = s.worldPos(browR);
    const Vec3 glab = (bl + br) * 0.5f - Vec3{0.f, 0.01f * hh, 0.f};
    out.push_back({info("Frown", WrinkleChannel::Glabella, 1.f), [=](const Vec3& p, std::uint8_t mat) {
        if (mat == eyeMat) return Vec3{0.f, 0.f, 0.f};
        return Vec3{0.012f, -0.014f, 0.004f} * hh * gauss(p - bl, 0.08f * hh) +
               Vec3{-0.012f, -0.014f, 0.004f} * hh * gauss(p - br, 0.08f * hh) +
               Vec3{0.f, -0.004f, 0.006f} * hh * gauss(p - glab, 0.05f * hh);
    }});
    // brow raise (frontalis): brows and forehead up
    const Vec3 forehead = (bl + br) * 0.5f + Vec3{0.f, 0.12f * hh, 0.f};
    out.push_back({info("BrowRaise", WrinkleChannel::Forehead, 1.f), [=](const Vec3& p, std::uint8_t mat) {
        if (mat == eyeMat) return Vec3{0.f, 0.f, 0.f};
        return Vec3{0.f, 0.020f, 0.f} * hh * (gauss(p - bl, 0.10f * hh) + gauss(p - br, 0.10f * hh)) +
               Vec3{0.f, 0.006f, 0.f} * hh * gauss(p - forehead, 0.16f * hh);
    }});
    // blinks: the upper lid rotates down over the eyeball around the eye center
    for (int sd = 0; sd < 2; ++sd) {
        const int e = sd == 0 ? eyeL : eyeR;
        const Vec3 ec = s.worldPos(e);
        const float er = s.nodes[static_cast<std::size_t>(e)].radius;
        out.push_back({info(sd == 0 ? "BlinkL" : "BlinkR", sd == 0 ? WrinkleChannel::CrowsFeetL : WrinkleChannel::CrowsFeetR, 1.f),
                       [=](const Vec3& p, std::uint8_t mat) {
                           if (mat == eyeMat) return Vec3{0.f, 0.f, 0.f};
                           const Vec3 r = p - ec;
                           const float w = fuhgl::math::smoothstep(1.8f * er, 1.2f * er, fuhgl::math::length(r)) *
                                           fuhgl::math::smoothstep(-0.15f * er, 0.35f * er, r.y) *
                                           fuhgl::math::smoothstep(-0.2f * er, 0.3f * er, r.z);
                           if (w <= 0.f) return Vec3{0.f, 0.f, 0.f};
                           return (rotateAroundX(r, 0.85f) - r) * w;
                       }});
    }
    return out;
}

// --- zombie helpers ---------------------------------------------------------------------

/// @brief Zombie params of the bind pose: same decay/wounds/missing parts, arms hanging.
procedural::ZombieParams restZombie(const procedural::ZombieParams& zp) {
    procedural::ZombieParams r = zp;
    r.armRaise = 0.f;
    if (r.bigWounds < 0) r.bigWounds = pd::zombieWoundCount(zp);
    return r;
}

/// @brief The clip posture: the rest skeleton with the outstretched zombie arms (same
/// rule as zombifySkeleton, applied as a rotation of the arm subtrees).
Skeleton zombiePosture(const Skeleton& rest, const procedural::ZombieParams& zp) {
    Skeleton s = rest;
    pd::raiseZombieArms(s, zp);
    s.finalize();
    return s;
}

} // namespace

// --- public building blocks -------------------------------------------------------------

SkeletonData skeletonFromProcedural(const Skeleton& skel) {
    SkeletonData sk;
    const procedural::CreatureRig rig = procedural::buildRig(skel);
    const std::size_t n = rig.jointCount(); // rig joints only (tissue nodes ride on them)
    sk.names = rig.names;
    sk.parent.resize(n);
    sk.primaryChild.resize(n);
    sk.mirror.resize(n);
    sk.part.resize(n);
    sk.side.resize(n);
    sk.bindPos = rig.restPos;
    for (std::size_t i = 0; i < n; ++i) {
        sk.parent[i] = static_cast<std::int16_t>(rig.parents[i]);
        sk.primaryChild[i] = static_cast<std::int16_t>(rig.primaryChild[i]);
        sk.part[i] = skel.nodes[i].part;
        sk.mirror[i] = static_cast<std::int16_t>(i);
        sk.side[i] = JointSide::Center;
    }
    for (std::size_t i = 0; i < n; ++i) {
        const std::string& nm = sk.names[i];
        if (nm.empty() || (nm.back() != 'L' && nm.back() != 'R')) continue;
        std::string other = nm;
        other.back() = nm.back() == 'L' ? 'R' : 'L';
        const int m = sk.find(other);
        if (m < 0) continue;
        sk.mirror[i] = static_cast<std::int16_t>(m);
        sk.side[i] = nm.back() == 'L' ? JointSide::Left : JointSide::Right;
    }
    sk.updateBindData();
    return sk;
}

void computeTangents(MeshStreams& m) {
    const std::uint32_t n = m.vertexCount;
    std::vector<Vec3> tan(n, Vec3{0.f, 0.f, 0.f}), bit(n, Vec3{0.f, 0.f, 0.f});
    for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const std::uint32_t i0 = m.indices[t], i1 = m.indices[t + 1], i2 = m.indices[t + 2];
        const Vec3 p0 = m.position(i0), e1 = m.position(i1) - p0, e2 = m.position(i2) - p0;
        float du1 = m.uv[i1].x - m.uv[i0].x, du2 = m.uv[i2].x - m.uv[i0].x;
        // u wraps around the body: unwrap seam triangles
        du1 -= std::round(du1);
        du2 -= std::round(du2);
        const float dv1 = m.uv[i1].y - m.uv[i0].y, dv2 = m.uv[i2].y - m.uv[i0].y;
        const float det = du1 * dv2 - du2 * dv1;
        if (std::fabs(det) < 1e-12f) continue;
        const float r = 1.f / det;
        const Vec3 sdir = (e1 * dv2 - e2 * dv1) * r;
        const Vec3 tdir = (e2 * du1 - e1 * du2) * r;
        // area weighting: |e1 x e2| scales both by the triangle size in 3D vs uv
        const float area = fuhgl::math::length(fuhgl::math::cross(e1, e2));
        const float sl = fuhgl::math::length(sdir), tl = fuhgl::math::length(tdir);
        const Vec3 sw = sl > 1e-12f ? sdir * (area / sl) : Vec3{0.f, 0.f, 0.f};
        const Vec3 tw = tl > 1e-12f ? tdir * (area / tl) : Vec3{0.f, 0.f, 0.f};
        for (std::uint32_t i : {i0, i1, i2}) {
            tan[i] += sw;
            bit[i] += tw;
        }
    }
    for (std::uint32_t v = 0; v < n; ++v) {
        const Vec3 nn = m.normal(v);
        Vec3 t = tan[v] - nn * fuhgl::math::dot(nn, tan[v]);
        float l = fuhgl::math::length(t);
        if (l < 1e-8f) {
            t = fuhgl::math::cross(nn, std::fabs(nn.y) < 0.9f ? Vec3{0.f, 1.f, 0.f} : Vec3{1.f, 0.f, 0.f});
            l = fuhgl::math::length(t);
        }
        t = t / l;
        const float hand = fuhgl::math::dot(fuhgl::math::cross(nn, t), bit[v]) < 0.f ? -1.f : 1.f;
        m.tangent[v] = Vec4{t.x, t.y, t.z, hand};
    }
}

void computeVertexNormals(const MeshStreams& topo, const float* px, const float* py, const float* pz,
                          FloatStream& nx, FloatStream& ny, FloatStream& nz) {
    const std::uint32_t n = topo.vertexCount;
    nx.assign(n, 0.f); ny.assign(n, 0.f); nz.assign(n, 0.f);
    for (std::size_t t = 0; t + 2 < topo.indices.size(); t += 3) {
        const std::uint32_t i0 = topo.indices[t], i1 = topo.indices[t + 1], i2 = topo.indices[t + 2];
        const Vec3 p0{px[i0], py[i0], pz[i0]};
        const Vec3 c = fuhgl::math::cross(Vec3{px[i1], py[i1], pz[i1]} - p0, Vec3{px[i2], py[i2], pz[i2]} - p0);
        for (std::uint32_t i : {i0, i1, i2}) { nx[i] += c.x; ny[i] += c.y; nz[i] += c.z; }
    }
    for (std::uint32_t v = 0; v < n; ++v) {
        const float l = std::sqrt(nx[v] * nx[v] + ny[v] * ny[v] + nz[v] * nz[v]);
        if (l > 1e-20f) { nx[v] /= l; ny[v] /= l; nz[v] /= l; }
        else { nx[v] = topo.nx[v]; ny[v] = topo.ny[v]; nz[v] = topo.nz[v]; }
    }
}

JointRegressor buildJointRegressor(const MeshStreams& m, const SkeletonData& sk, int clusterSize) {
    JointRegressor reg;
    const std::size_t nj = sk.jointCount();
    reg.offset.assign(nj + 1, 0u);
    const std::uint32_t nv = m.vertexCount;
    if (nv == 0) return reg;
    const std::uint32_t initialK = std::min<std::uint32_t>(nv, static_cast<std::uint32_t>(std::max(8, clusterSize)));
    std::vector<std::pair<float, std::uint32_t>> dist(nv);
    for (std::size_t j = 0; j < nj; ++j) {
        const Vec3 J = sk.bindPos[j];
        for (std::uint32_t v = 0; v < nv; ++v) {
            const Vec3 d = m.position(v) - J;
            dist[v] = {fuhgl::math::dot(d, d), v};
        }
        std::uint32_t K = initialK;
        for (;;) {
            std::nth_element(dist.begin(), dist.begin() + (K - 1), dist.end());
            std::sort(dist.begin(), dist.begin() + K);
            const float sigma2 = std::fmax(1e-10f, 0.5f * dist[K - 1].first);
            // prior: Gaussian of the distance, boosted by the vertex' skin weight to the joint
            std::vector<double> a0(K);
            double sum = 0.0;
            for (std::uint32_t k = 0; k < K; ++k) {
                const std::uint32_t v = dist[k].second;
                float sw = 0.f;
                for (int i = 0; i < 4; ++i)
                    if (m.skin[v].joint[static_cast<std::size_t>(i)] == j) sw += m.skin[v].weightF(i);
                a0[k] = std::exp(-dist[k].first / sigma2) * (0.25 + sw);
                sum += a0[k];
            }
            for (double& w : a0) w /= sum;
            // weighted minimum-norm correction a = a0 + D A^T mu with D = diag(a0),
            // A = [V - J; 1]: (A D A^T) mu = b - A a0, b = (0, 0, 0, 1)
            double M[4][5] = {};
            double r[4] = {0.0, 0.0, 0.0, 0.0};
            for (std::uint32_t k = 0; k < K; ++k) {
                const Vec3 d = m.position(dist[k].second) - J;
                const double col[4] = {d.x, d.y, d.z, 1.0};
                for (int i = 0; i < 4; ++i) {
                    r[i] += col[i] * a0[k];
                    for (int c = 0; c < 4; ++c) M[i][c] += col[i] * a0[k] * col[c];
                }
            }
            const double b[4] = {0.0, 0.0, 0.0, 1.0};
            double trace = 0.0;
            for (int i = 0; i < 4; ++i) trace += M[i][i];
            for (int i = 0; i < 4; ++i) {
                M[i][i] += 1e-12 * trace;
                M[i][4] = b[i] - r[i];
            }
            for (int c = 0; c < 4; ++c) { // Gaussian elimination with partial pivoting
                int piv = c;
                for (int i = c + 1; i < 4; ++i)
                    if (std::fabs(M[i][c]) > std::fabs(M[piv][c])) piv = i;
                for (int k = 0; k < 5; ++k) std::swap(M[c][k], M[piv][k]);
                const double dpiv = std::fabs(M[c][c]) > 1e-300 ? M[c][c] : 1e-300;
                for (int i = 0; i < 4; ++i) {
                    if (i == c) continue;
                    const double f = M[i][c] / dpiv;
                    for (int k = c; k < 5; ++k) M[i][k] -= f * M[c][k];
                }
            }
            double mu[4];
            for (int i = 0; i < 4; ++i) mu[i] = M[i][4] / (std::fabs(M[i][i]) > 1e-300 ? M[i][i] : 1e-300);
            std::vector<float> weights(K);
            double weightMagnitude = 0.0, sumWeight = 0.0, errorX = 0.0, errorY = 0.0, errorZ = 0.0;
            for (std::uint32_t k = 0; k < K; ++k) {
                const Vec3 d = m.position(dist[k].second) - J;
                const double w = a0[k] * (1.0 + mu[0] * d.x + mu[1] * d.y + mu[2] * d.z + mu[3]);
                weights[k] = static_cast<float>(w);
                const double storedWeight = weights[k];
                weightMagnitude += std::fabs(storedWeight);
                sumWeight += storedWeight;
                errorX += storedWeight * d.x;
                errorY += storedWeight * d.y;
                errorZ += storedWeight * d.z;
            }
            // Dense, near-coplanar facial samples can yield huge opposing weights,
            // especially for internal pivots such as the jaw hinge. Widen the
            // neighbourhood until the stored float weights are well-conditioned.
            if (K < nv && (weightMagnitude > 64.0 || std::fabs(sumWeight - 1.0) > 2e-6 ||
                           std::sqrt(errorX * errorX + errorY * errorY + errorZ * errorZ) > 2e-6)) {
                K += std::min(K, nv - K);
                continue;
            }
            reg.offset[j] = static_cast<std::uint32_t>(reg.vertex.size());
            for (std::uint32_t k = 0; k < K; ++k) {
                reg.vertex.push_back(dist[k].second);
                reg.weight.push_back(weights[k]);
            }
            break;
        }
    }
    reg.offset[nj] = static_cast<std::uint32_t>(reg.vertex.size());
    return reg;
}

void transferToShape(const MeshStreams& base, const Skeleton& baseSkel, const Skeleton& targetSkel,
                     const Anatomy& targetAnatomy, int iterations, unsigned threads, MorphedMesh& out) {
    const std::uint32_t n = base.vertexCount;
    out.resize(n);
    const std::size_t nj = static_cast<std::size_t>(baseSkel.jointCount()); // skin weights reference joints only
    const procedural::CreatureRig rig = procedural::buildRig(baseSkel);

    // per base joint: affine bone map into the target skeleton
    struct JointMap {
        Vec3 o0, o1, u0, u1;
        Quat q;
        float axial = 1.f, radial = 1.f;
        Vec3 ell{1.f, 1.f, 1.f};
        bool bone = false;
    };
    std::vector<int> match(nj, -1);
    for (std::size_t j = 0; j < nj; ++j) match[j] = findNode(targetSkel, baseSkel.nodes[j].name);
    std::vector<JointMap> maps(nj);
    for (std::size_t j = 0; j < nj; ++j) {
        int src = static_cast<int>(j);
        while (src >= 0 && match[static_cast<std::size_t>(src)] < 0) src = baseSkel.nodes[static_cast<std::size_t>(src)].parent;
        if (src < 0) { // no common ancestor: identity relative to the roots
            maps[j].o0 = baseSkel.worldPos(0);
            maps[j].o1 = targetSkel.nodes.empty() ? maps[j].o0 : targetSkel.worldPos(0);
            continue;
        }
        const std::size_t sj = static_cast<std::size_t>(src);
        const int tj = match[sj];
        const procedural::SkeletonNode& b0 = baseSkel.nodes[sj];
        const procedural::SkeletonNode& b1 = targetSkel.nodes[static_cast<std::size_t>(tj)];
        JointMap& M = maps[j];
        M.o0 = baseSkel.worldPos(static_cast<int>(sj));
        M.o1 = targetSkel.worldPos(tj);
        const int c = rig.primaryChild[sj];
        const int tc = c >= 0 ? match[static_cast<std::size_t>(c)] : -1;
        if (c >= 0 && tc >= 0) {
            const Vec3 d0 = baseSkel.worldPos(c) - M.o0, d1 = targetSkel.worldPos(tc) - M.o1;
            const float l0 = fuhgl::math::length(d0), l1 = fuhgl::math::length(d1);
            if (l0 > 1e-6f && l1 > 1e-6f) {
                M.bone = true;
                M.u0 = d0 / l0;
                M.u1 = d1 / l1;
                M.q = shortestArc(d0, d1);
                M.axial = l1 / l0;
                const float r0 = b0.radius + baseSkel.nodes[static_cast<std::size_t>(c)].radius;
                const float r1 = b1.radius + targetSkel.nodes[static_cast<std::size_t>(tc)].radius;
                M.radial = r0 > 1e-6f ? r1 / r0 : 1.f;
            }
        }
        if (!M.bone) {
            const Vec3 e0 = b0.ellipsoid * b0.radius, e1 = b1.ellipsoid * b1.radius;
            M.ell = Vec3{e0.x > 1e-6f ? e1.x / e0.x : 1.f, e0.y > 1e-6f ? e1.y / e0.y : 1.f,
                         e0.z > 1e-6f ? e1.z / e0.z : 1.f};
        }
    }
    const auto mapPoint = [&](const JointMap& M, const Vec3& p) {
        const Vec3 r = p - M.o0;
        if (!M.bone) return M.o1 + r * M.ell;
        const float ax = fuhgl::math::dot(r, M.u0);
        const Vec3 rad = r - M.u0 * ax;
        return M.o1 + M.u1 * (ax * M.axial) + (M.q * rad) * M.radial;
    };

    const procedural::AnatomyField field(targetSkel, targetAnatomy);
    const float k = std::fmax(1e-4f, targetAnatomy.skinBlendK);
    const float h = std::fmax(1e-4f, 0.05f * k);
    const float maxStep = std::fmax(0.5f * k, 4.f * h);
    parallelFor(n, threads, [&](std::uint32_t b, std::uint32_t e) {
        for (std::uint32_t v = b; v < e; ++v) {
            const Vec3 p0 = base.position(v);
            Vec3 p{0.f, 0.f, 0.f};
            float wsum = 0.f;
            const SkinInfluence& s = base.skin[v];
            for (int i = 0; i < 4; ++i) {
                const float w = s.weightF(i);
                const std::size_t j = s.joint[static_cast<std::size_t>(i)];
                if (w <= 0.f || j >= nj) continue;
                p += mapPoint(maps[j], p0) * w;
                wsum += w;
            }
            p = wsum > 0.f ? p / wsum : p0;
            if (base.region[v] == BodyRegion::Hair) { // strands follow the bone maps, never the skin
                out.px[v] = p.x; out.py[v] = p.y; out.pz[v] = p.z;
                out.nx[v] = base.nx[v]; out.ny[v] = base.ny[v]; out.nz[v] = base.nz[v];
                out.tangent[v] = base.tangent[v];
                continue;
            }
            // Newton projection onto the target's zero level set (step limited)
            for (int it = 0; it < iterations; ++it) {
                const float f = field(p);
                if (std::fabs(f) < 1e-5f) break;
                const Vec3 g = field.gradient(p, h);
                const float g2 = fuhgl::math::dot(g, g);
                if (g2 < 1e-12f) break;
                Vec3 step = g * (f / g2);
                const float sl = fuhgl::math::length(step);
                if (sl > maxStep) step = step * (maxStep / sl);
                p -= step;
            }
            Vec3 nn = field.gradient(p, h);
            const float nl = fuhgl::math::length(nn);
            nn = nl > 1e-9f ? nn / nl : base.normal(v);
            out.px[v] = p.x; out.py[v] = p.y; out.pz[v] = p.z;
            out.nx[v] = nn.x; out.ny[v] = nn.y; out.nz[v] = nn.z;
            out.tangent[v] = base.tangent[v];
        }
    });
}

fuhgl::render::MeshData toMeshData(const MeshStreams& m, const MorphedMesh* morphed) {
    fuhgl::render::MeshData md;
    md.vertices.resize(static_cast<std::size_t>(m.vertexCount) * 11u);
    const bool useM = morphed && morphed->vertexCount == m.vertexCount;
    for (std::uint32_t v = 0; v < m.vertexCount; ++v) {
        float* f = &md.vertices[static_cast<std::size_t>(v) * 11u];
        f[0] = useM ? morphed->px[v] : m.px[v];
        f[1] = useM ? morphed->py[v] : m.py[v];
        f[2] = useM ? morphed->pz[v] : m.pz[v];
        f[3] = useM ? morphed->nx[v] : m.nx[v];
        f[4] = useM ? morphed->ny[v] : m.ny[v];
        f[5] = useM ? morphed->nz[v] : m.nz[v];
        const std::uint32_t c = m.color[v];
        f[6] = static_cast<float>(c & 0xFFu) / 255.f;
        f[7] = static_cast<float>((c >> 8) & 0xFFu) / 255.f;
        f[8] = static_cast<float>((c >> 16) & 0xFFu) / 255.f;
        f[9] = m.uv[v].x;
        f[10] = m.uv[v].y;
    }
    md.indices = m.indices;
    return md;
}

anim::SkinWeights toSkinWeights(const MeshStreams& m) {
    anim::SkinWeights sw;
    sw.joints.resize(static_cast<std::size_t>(m.vertexCount) * 4u);
    sw.weights.resize(static_cast<std::size_t>(m.vertexCount) * 4u);
    for (std::uint32_t v = 0; v < m.vertexCount; ++v)
        for (int k = 0; k < 4; ++k) {
            const std::size_t i = static_cast<std::size_t>(v) * 4u + static_cast<std::size_t>(k);
            sw.joints[i] = static_cast<std::uint8_t>(std::min<std::uint16_t>(255u, m.skin[v].joint[static_cast<std::size_t>(k)]));
            sw.weights[i] = m.skin[v].weightF(k);
        }
    return sw;
}

procedural::CreatureRig toCreatureRig(const SkeletonData& sk) {
    procedural::CreatureRig rig;
    rig.names = sk.names;
    rig.restPos = sk.bindPos;
    rig.inverseBind = sk.inverseBind;
    rig.parents.assign(sk.parent.begin(), sk.parent.end());
    rig.primaryChild.assign(sk.primaryChild.begin(), sk.primaryChild.end());
    return rig;
}

// --- humans -----------------------------------------------------------------------------

CharacterAsset bakeHumanCharacter(const procedural::HumanTraits& traits, unsigned seed,
                                  const CharacterBakeOptions& opt, const procedural::ZombieParams* zombie) {
    using namespace procedural;
    HumanBlueprint bp0 = deriveHumanBlueprint(traits, seed);
    bool strands = false;
    for (int c : opt.hairStrands) strands = strands || c > 0;
    const HumanModeParams& mode = opt.mode;
    const bool modeOn = mode.mode != HumanMode::Normal && mode.strength > 0.f && !zombie;
    if (modeOn && (mode.mode == HumanMode::Robot || mode.mode == HumanMode::Demon)) bp0.hair = HairStyle::Bald;
    if (bp0.hair == HairStyle::Bald) strands = false;
    bp0.strandHair = strands;
    HumanTraits fixedTraits = traits;
    fixedTraits.hair = bp0.hair; // targets keep the hair style of the base
    const ZombieParams zr = zombie ? restZombie(*zombie) : ZombieParams{};

    // one shape from (traits, blueprint modifier, zombie params)
    const auto makeShape = [&](const HumanTraits& t, const std::function<void(HumanBlueprint&)>& bpMod,
                               const ZombieParams* zp) {
        HumanBlueprint bp = deriveHumanBlueprint(t, seed);
        bp.hair = bp0.hair;
        bp.hairVolume = bp0.hairVolume;
        bp.strandHair = strands;
        if (bpMod) bpMod(bp);
        ShapeDef sd;
        sd.skel = buildHumanSkeleton(bp);
        sd.anatomy = deriveHumanAnatomy(bp);
        if (zp) {
            zombifySkeleton(sd.skel, *zp);
            sd.anatomy = zombifyAnatomy(sd.anatomy, sd.skel, *zp);
            // monster reference "Zombie": loose torn trousers down to mid-shin (zombifyLook)
            if (!opt.nude && zp->decay > 0.f) addHumanPants(sd.skel, bp.stature, 0.565f, 0.215f, 1.05f);
        }
        if (modeOn) {
            modeSkeleton(sd.skel, mode);
            sd.anatomy = modeAnatomy(sd.anatomy, mode);
        }
        return sd;
    };

    BakeInput in;
    in.kind = CharacterKind::Human;
    in.zombie = zombie != nullptr;
    in.seed = seed;
    in.name = std::string(zombie ? "zombie_" : "human_") + (traits.sex == Sex::Male ? "male_" : "female_") +
              std::to_string(static_cast<int>(std::lround(traits.ageYears))) + "_" + std::to_string(seed);
    in.base = makeShape(fixedTraits, nullptr, zombie ? &zr : nullptr);

    HumanLook look = deriveHumanLook(traits, seed);
    if (zombie) look = zombifyLook(look, *zombie);
    if (modeOn) look = modeLook(look, mode);
    if (opt.nude) look.nude = true;
    const HumanBlueprint bpPaint = bp0;
    const Skeleton* baseSkel = &in.base.skel;
    const Anatomy* baseAn = &in.base.anatomy;
    in.paint = [=](SurfaceMasks& surf) { paintHuman(surf, *baseSkel, bpPaint, look, *baseAn); };
    {
        const std::vector<int> heads = opt.headResolutions;
        in.headResolution = [heads](std::size_t lod) { return lod < heads.size() ? heads[lod] : 0; };
    }
    {
        const Vec3 lashColor = fuhgl::math::lerp(look.hair, Vec3{0.03f, 0.025f, 0.02f}, 0.75f);
        const Skeleton* ls = &in.base.skel;
        in.lashes = [=](std::size_t lod) {
            return lod < 2 && bpPaint.age >= 1.f ? makeLashes(*ls, lashColor, seed) : fuhgl::render::MeshData{};
        };
    }
    if (strands && bp0.hair != HairStyle::Bald) {
        const std::vector<int> budget = opt.hairStrands;
        in.hair = [=](std::size_t lod) {
            HairParams hp;
            hp.strands = lod < budget.size() ? budget[lod] : 0;
            if (hp.strands <= 0) return fuhgl::render::MeshData{};
            // Distributed, finer locks; coarser LODs
            // keep the coverage with fewer, wider ribbons
            hp.strandsPerClump = 6;
            hp.clump = 0.58f;
            const float cover = std::sqrt(4200.f / static_cast<float>(hp.strands));
            hp.width = (bpPaint.hair == HairStyle::Long ? 0.0058f : 0.0042f) * (bpPaint.stature / 1.7f) * cover;
            return generateHair(*baseSkel, bpPaint, look, *baseAn, hp, seed);
        };
    }

    const auto variant = [&](const char* name, MorphCategory cat, float minW, float maxW, const HumanTraits& t,
                             const std::function<void(HumanBlueprint&)>& bpMod, const ZombieParams* zp) {
        ShapeVariant v;
        v.info.name = name;
        v.info.category = cat;
        v.info.minWeight = minW;
        v.info.maxWeight = maxW;
        v.shape = makeShape(t, bpMod, zp);
        in.variants.push_back(std::move(v));
    };
    const ZombieParams* zrp = zombie ? &zr : nullptr;
    if (opt.bodyTargets) {
        HumanTraits t = fixedTraits;
        t.heightScale = traits.heightScale * 1.10f;
        variant("Height", MorphCategory::Body, -1.f, 1.f, t, nullptr, zrp);
        t = fixedTraits;
        t.bodyFat = std::fmin(1.f, traits.bodyFat + 0.4f);
        variant("Weight", MorphCategory::Body, 0.f, 1.f, t, nullptr, zrp);
        t = fixedTraits;
        t.bodyFat = std::fmax(0.f, traits.bodyFat - 0.3f);
        variant("Thin", MorphCategory::Body, 0.f, 1.f, t, nullptr, zrp);
        t = fixedTraits;
        t.muscle = std::fmin(1.f, traits.muscle + 0.45f);
        variant("Muscle", MorphCategory::Body, 0.f, 1.f, t, nullptr, zrp);
        t = fixedTraits;
        t.ageYears = traits.ageYears < 20.f ? traits.ageYears + 15.f : std::fmin(95.f, traits.ageYears + 35.f);
        variant("Age", MorphCategory::Body, 0.f, 1.f, t, nullptr, zrp);
        t = fixedTraits;
        t.sex = traits.sex == Sex::Male ? Sex::Female : Sex::Male;
        variant(traits.sex == Sex::Male ? "Feminine" : "Masculine", MorphCategory::Body, 0.f, 1.f, t, nullptr, zrp);
    }
    if (opt.faceTargets) {
        variant("Jaw", MorphCategory::Face, -1.f, 1.f, fixedTraits,
                [](HumanBlueprint& bp) { bp.jaw = std::fmin(1.f, bp.jaw + 0.45f); }, zrp);
        variant("BrowRidge", MorphCategory::Face, 0.f, 1.f, fixedTraits,
                [](HumanBlueprint& bp) { bp.browRidge = std::fmin(1.f, bp.browRidge + 0.6f); }, zrp);
    }
    if (zombie) {
        ZombieParams zd = zr;
        zd.decay = std::fmin(1.f, zr.decay + 0.3f);
        variant("Decay", MorphCategory::Zombie, 0.f, 1.f, fixedTraits, nullptr, &zd);
    }
    if (opt.expressions) in.analytic = humanExpressions(in.base.skel, zombie != nullptr);
    setupHumanFace(in);

    in.gait = deriveHumanGait(bp0);
    if (modeOn) in.gait = modeGait(in.gait, mode);
    // the bind pose is the rigging A-pose (arms 40 deg); the clips start from relaxed arms
    in.posture = humanArmRestPosture(in.base.skel);
    in.hasPosture = true;
    if (zombie) {
        in.gait = zombifyGait(in.gait, *zombie);
        in.posture = zombiePosture(in.posture, *zombie);
    }

    addBaseTextures(in.materials, in.name, opt.textureSize, true, true, in.materials.skin.detailTiling);
    in.materials.eye.irisColor = look.iris;
    in.materials.eye.irisRadius = 0.58f;  // visible iris incl. the corneal magnification (sheet)
    {
        // freckles on light skin (seeded: some people have many, most few), flush everywhere
        const float light = 1.f - fuhgl::math::clamp(traits.skinTone, 0.f, 1.f);
        const float h = pd::hash01(seed, 77u);
        in.materials.skin.freckles = light * light * (h < 0.35f ? 0.55f + 0.4f * h : 0.12f * h);
        in.materials.skin.redness = 0.25f + 0.25f * light;
        in.materials.skin.mottle = 0.5f;
        if (zombie) { in.materials.skin.redness = 0.f; in.materials.skin.freckles *= 0.3f; }
    }
    in.materials.eye.pupilRadius = 0.24f;
    in.materials.eye.scleraColor = look.sclera;
    if (zombie) {
        const float d = pd::clamp01(zombie->decay);
        SkinMaterial& sk = in.materials.skin;
        sk.lobeRoughness0 = pd::lerpF(sk.lobeRoughness0, 0.66f, d); // dry, dead skin
        sk.lobeMix = pd::lerpF(sk.lobeMix, 0.04f, d);
        sk.sssWidth = pd::lerpF(sk.sssWidth, 0.005f, d);            // no blood flow: less scatter
        sk.scatterFalloff = fuhgl::math::lerp(sk.scatterFalloff, Vec3{0.7f, 0.5f, 0.38f}, d);
        in.materials.eye.milkiness = 0.5f + 0.5f * d;
        in.materials.zombie.decay = d;
        in.materials.zombie.rotColor = look.rotColor;
        in.materials.zombie.bloodColor = look.bloodColor;
        in.materials.zombie.woundColor = look.woundColor;
    }
    CharacterAsset a = bakeGeneric(in, opt);
    return a;
}

// --- creatures --------------------------------------------------------------------------

CharacterAsset bakeCreatureCharacter(const procedural::Ecology& eco, unsigned seed,
                                     const CharacterBakeOptions& opt, const procedural::ZombieParams* zombie) {
    using namespace procedural;
    const ZombieParams zr = zombie ? restZombie(*zombie) : ZombieParams{};
    const ZombieParams* zrp = zombie ? &zr : nullptr;
    const auto makeShape = [&](const Ecology& e, const std::function<void(Blueprint&)>& bpMod, const ZombieParams* zp) {
        Blueprint bp = deriveBlueprint(e, seed);
        if (bpMod) bpMod(bp);
        ShapeDef sd;
        sd.skel = buildBlueprintSkeleton(bp);
        sd.anatomy = deriveAnatomy(bp);
        if (zp) {
            zombifySkeleton(sd.skel, *zp);
            sd.anatomy = zombifyAnatomy(sd.anatomy, sd.skel, *zp);
        }
        return sd;
    };

    BakeInput in;
    in.kind = CharacterKind::Creature;
    in.zombie = zombie != nullptr;
    in.seed = seed;
    in.name = std::string(zombie ? "zombie_creature_" : "creature_") +
              std::to_string(static_cast<int>(std::lround(eco.bodyMassKg))) + "kg_" + std::to_string(seed);
    in.base = makeShape(eco, nullptr, zrp);
    Palette pal = derivePalette(eco);
    if (zombie) pal = zombifyPalette(pal, *zombie);
    const Pattern pat = derivePattern(eco, seed);
    const Skeleton* baseSkel = &in.base.skel;
    const Anatomy* baseAn = &in.base.anatomy;
    in.paint = [=](SurfaceMasks& surf) { paintSurface(surf, *baseSkel, *baseAn, pal, pat); };

    const auto variant = [&](const char* name, MorphCategory cat, float minW, float maxW, const Ecology& e,
                             const std::function<void(Blueprint&)>& bpMod, const ZombieParams* zp) {
        ShapeVariant v;
        v.info.name = name;
        v.info.category = cat;
        v.info.minWeight = minW;
        v.info.maxWeight = maxW;
        v.shape = makeShape(e, bpMod, zp);
        in.variants.push_back(std::move(v));
    };
    const Blueprint bp0 = deriveBlueprint(eco, seed);
    if (opt.bodyTargets) {
        Ecology heavy = eco;
        heavy.bodyMassKg = eco.bodyMassKg * 1.6f;
        variant("Mass", MorphCategory::Body, -1.f, 1.f, heavy, nullptr, zrp);
        variant("Fat", MorphCategory::Body, 0.f, 1.f, eco,
                [](Blueprint& b) { b.fatThickness += 0.15f * b.bodyRadius; }, zrp);
        variant("LegLength", MorphCategory::Body, -1.f, 1.f, eco, [](Blueprint& b) { b.legLength *= 1.2f; }, zrp);
        if (bp0.neckLength > 1e-3f)
            variant("NeckLength", MorphCategory::Body, -1.f, 1.f, eco, [](Blueprint& b) { b.neckLength *= 1.3f; }, zrp);
        variant("HeadSize", MorphCategory::Body, -1.f, 1.f, eco, [](Blueprint& b) { b.headSize *= 1.2f; }, zrp);
    }
    if (zombie) {
        ZombieParams zd = zr;
        zd.decay = std::fmin(1.f, zr.decay + 0.3f);
        variant("Decay", MorphCategory::Zombie, 0.f, 1.f, eco, nullptr, &zd);
    }
    in.gait = deriveGait(bp0);
    if (zombie) {
        in.gait = zombifyGait(in.gait, *zombie);
        in.posture = zombiePosture(in.base.skel, *zombie);
        in.hasPosture = true;
    }
    in.materials.skin.detailTiling = 20.f / std::fmax(0.2f, bp0.bodyRadius * 3.f); // scales/hide grain
    addBaseTextures(in.materials, in.name, opt.textureSize, false,
                    findNode(in.base.skel, "eyeL") >= 0 && findNode(in.base.skel, "eyeR") >= 0,
                    in.materials.skin.detailTiling);
    SkinMaterial& sk = in.materials.skin;
    sk.lobeRoughness0 = std::fmax(0.3f, pal.roughness);
    sk.lobeMix = 0.08f;
    sk.sssWidth = 0.04f * bp0.bodyRadius;
    in.materials.eye.irisColor = pal.accent;
    {
        const int eL = findNode(in.base.skel, "eyeL"), eR = findNode(in.base.skel, "eyeR");
        if (eL >= 0 && eR >= 0) {
            in.materials.eye.centerL = in.base.skel.worldPos(eL);
            in.materials.eye.centerR = in.base.skel.worldPos(eR);
            in.materials.eye.eyeRadius = in.base.skel.nodes[static_cast<std::size_t>(eL)].radius;
            in.materials.eye.irisRadius = 0.75f; // animal eyes: large iris, little sclera
            in.materials.eye.scleraColor = pal.accent * 0.35f;
        }
    }
    if (zombie) {
        const float d = pd::clamp01(zombie->decay);
        in.materials.eye.milkiness = 0.5f + 0.5f * d;
        in.materials.zombie.decay = d;
        in.materials.zombie.rotColor = pal.rotColor;
        in.materials.zombie.bloodColor = pal.bloodColor;
        in.materials.zombie.woundColor = pal.woundColor;
    }
    return bakeGeneric(in, opt);
}

} // namespace fuhglgraphics::character
