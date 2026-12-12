#include "fuhglgraphics/procedural/scan_asset.hpp"

#include "fuhglgraphics/procedural/noise.hpp"

#include <fuhgl/render/simplify.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace fuhglgraphics::procedural {

using fuhgl::math::Vec2;
using fuhgl::math::Vec3;
using fuhgl::render::MeshData;

namespace {

constexpr int kF = MeshData::kFloatsPerVertex; // pos 0..2, normal 3..5, color 6..8, uv 9..10

float clamp01(float v) { return std::min(1.f, std::max(0.f, v)); }
float smoothstepf(float a, float b, float x) {
    const float t = clamp01((x - a) / (b - a));
    return t * t * (3.f - 2.f * t);
}
float srgbToLinear(std::uint8_t v) { return std::pow(static_cast<float>(v) / 255.f, 2.2f); }
std::uint8_t linearToSrgb(float v) {
    return static_cast<std::uint8_t>(std::lround(std::pow(clamp01(v), 1.f / 2.2f) * 255.f));
}
std::uint8_t unorm8(float v) { return static_cast<std::uint8_t>(std::lround(clamp01(v) * 255.f)); }
float lum(const Vec3& c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }

std::uint32_t hashU(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}
float hash01(std::uint32_t x) { return static_cast<float>(hashU(x) & 0xffffffu) / 16777215.f; }

/// The radial field with its noise instance (Noise construction builds tables: once per asset).
struct RockField {
    const ScanRockParams& p;
    Noise noise;
    Vec3 off1, off2, off3;
    struct Cut {
        Vec3 n;
        float dist;
    };
    std::vector<Cut> cuts; // planar fractures: the angular facets of a broken boulder
    explicit RockField(const ScanRockParams& prm)
        : p(prm), noise(prm.seed),
          off1(static_cast<float>(prm.seed % 97u) * 1.31f, 3.7f, 11.2f),
          off2(5.1f, static_cast<float>(prm.seed % 53u) * 0.77f, 2.9f),
          off3(9.4f, 1.3f, static_cast<float>(prm.seed % 31u) * 1.9f) {
        for (int k = 0; k < prm.fractures; ++k) {
            const std::uint32_t h = prm.seed * 7919u + static_cast<std::uint32_t>(k) * 104729u;
            const float z = hash01(h) * 1.6f - 0.6f; // mostly sideways / upward facing cuts
            const float a = hash01(h ^ 0x5bd1e995u) * 6.2831853f;
            const float rr = std::sqrt(std::max(0.f, 1.f - z * z));
            const Vec3 n(rr * std::cos(a), z, rr * std::sin(a));
            cuts.push_back({n, ellipsoid(n) * (0.74f + 0.2f * hash01(h ^ 0x27d4eb2du))});
        }
    }
    float ellipsoid(const Vec3& d) const {
        const Vec3 s = p.scale;
        return p.radius / std::sqrt((d.x / s.x) * (d.x / s.x) + (d.y / s.y) * (d.y / s.y) + (d.z / s.z) * (d.z / s.z));
    }
    static float smin(float a, float b, float k) {
        const float hm = clamp01(0.5f + 0.5f * (b - a) / k);
        return b + (a - b) * hm - k * hm * (1.f - hm);
    }

    float fbm(const Vec3& q, int oct) const {
        float s = 0.f, a = 0.5f, f = 1.f;
        for (int i = 0; i < oct; ++i) {
            s += a * noise.perlin3(q.x * f, q.y * f, q.z * f);
            f *= 2.03f;
            a *= 0.5f;
        }
        return s; // ~[-1, 1]
    }
    float crack(const Vec3& d) const {
        const Vec3 q = d * 2.4f + off2;
        const float c = 1.f - std::fabs(noise.perlin3(q.x, q.y, q.z) + 0.3f * noise.perlin3(q.x * 2.1f, q.y * 2.1f, q.z * 2.1f));
        return std::pow(clamp01(c), 9.f);
    }
    float radius(const Vec3& d) const {
        float r = ellipsoid(d) * (1.f + p.roughness * fbm(d * 1.5f + off1, 6));
        for (const Cut& c : cuts) { // fracture planes, slightly wavy, with rounded edges
            const float cd = dot(d, c.n);
            if (cd <= 0.05f) continue;
            const float wav = 1.f + 0.25f * p.roughness * fbm(d * 4.f + off3, 3);
            r = smin(r, c.dist * wav / cd, 0.06f * p.radius);
        }
        r *= 1.f - p.cracks * crack(d);
        // strata: thin horizontal terraces
        const float h = r * d.y / std::max(p.radius, 1e-3f);
        r *= 1.f + p.strata * std::sin(h * 38.f + 2.f * noise.perlin3(d.x * 3.f, d.y * 3.f, d.z * 3.f));
        if (d.y < -1e-3f) { // flat base (smooth min against the plane y = -flatBase*radius)
            const float plane = p.flatBase * p.radius / -d.y;
            const float k = 0.08f * p.radius;
            const float hmix = clamp01(0.5f + 0.5f * (plane - r) / k);
            r = plane + (r - plane) * hmix - k * hmix * (1.f - hmix);
        }
        return r;
    }
    Vec3 point(const Vec3& d) const { return d * radius(d); }
    /// outward surface normal of S(d) = R(d) d by finite differences on the sphere
    Vec3 normal(const Vec3& d, float eps = 2.5e-3f) const {
        const Vec3 a = std::fabs(d.y) < 0.9f ? Vec3(0.f, 1.f, 0.f) : Vec3(1.f, 0.f, 0.f);
        const Vec3 t1 = normalize(cross(a, d)), t2 = cross(d, t1);
        const Vec3 p0 = point(d), p1 = point(normalize(d + t1 * eps)), p2 = point(normalize(d + t2 * eps));
        Vec3 n = normalize(cross(p1 - p0, p2 - p0));
        if (dot(n, d) < 0.f) n = n * -1.f;
        return n;
    }
};

/// Cube-map table of R(d) for the AO march (bilinear inside a face).
struct RadiusTable {
    int res = 0;
    std::vector<float> r;
    static void faceOf(const Vec3& d, int& face, float& u, float& v) {
        const float ax = std::fabs(d.x), ay = std::fabs(d.y), az = std::fabs(d.z);
        if (ax >= ay && ax >= az) { face = d.x > 0 ? 0 : 1; u = d.z / ax; v = d.y / ax; }
        else if (ay >= az) { face = d.y > 0 ? 2 : 3; u = d.x / ay; v = d.z / ay; }
        else { face = d.z > 0 ? 4 : 5; u = d.x / az; v = d.y / az; }
    }
    static Vec3 dirOf(int face, float u, float v) {
        switch (face) {
        case 0: return normalize(Vec3(1.f, v, u));
        case 1: return normalize(Vec3(-1.f, v, u));
        case 2: return normalize(Vec3(u, 1.f, v));
        case 3: return normalize(Vec3(u, -1.f, v));
        case 4: return normalize(Vec3(u, v, 1.f));
        default: return normalize(Vec3(u, v, -1.f));
        }
    }
    void build(const RockField& f, int n) {
        res = n;
        r.resize(static_cast<std::size_t>(6 * n * n));
        for (int face = 0; face < 6; ++face)
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i) {
                    const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(n) * 2.f - 1.f;
                    const float v = (static_cast<float>(j) + 0.5f) / static_cast<float>(n) * 2.f - 1.f;
                    r[static_cast<std::size_t>((face * n + j) * n + i)] = f.radius(dirOf(face, u, v));
                }
    }
    float sample(const Vec3& d) const {
        int face;
        float u, v;
        faceOf(d, face, u, v);
        const float x = std::min(std::max((u * 0.5f + 0.5f) * static_cast<float>(res) - 0.5f, 0.f), static_cast<float>(res - 1));
        const float y = std::min(std::max((v * 0.5f + 0.5f) * static_cast<float>(res) - 0.5f, 0.f), static_cast<float>(res - 1));
        const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
        const int x1 = std::min(x0 + 1, res - 1), y1 = std::min(y0 + 1, res - 1);
        const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
        auto at = [&](int i, int j) { return r[static_cast<std::size_t>((face * res + j) * res + i)]; };
        return (at(x0, y0) * (1.f - fx) + at(x1, y0) * fx) * (1.f - fy) + (at(x0, y1) * (1.f - fx) + at(x1, y1) * fx) * fy;
    }
};

MeshData icosphere(int subdivisions) {
    const float t = (1.f + std::sqrt(5.f)) * 0.5f;
    std::vector<Vec3> v = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
                           {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
    for (Vec3& p : v) p = normalize(p);
    std::vector<unsigned> idx = {0, 11, 5, 0, 5, 1, 0, 1, 7, 0, 7, 10, 0, 10, 11, 1, 5, 9, 5, 11, 4, 11, 10, 2, 10, 7, 6,
                                 7, 1, 8, 3, 9, 4, 3, 4, 2, 3, 2, 6, 3, 6, 8, 3, 8, 9, 4, 9, 5, 2, 4, 11, 6, 2, 10, 8, 6, 7,
                                 9, 8, 1};
    for (int s = 0; s < subdivisions; ++s) {
        std::unordered_map<std::uint64_t, unsigned> mid;
        auto midpoint = [&](unsigned a, unsigned b) {
            const std::uint64_t key = (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
            auto it = mid.find(key);
            if (it != mid.end()) return it->second;
            v.push_back(normalize((v[a] + v[b]) * 0.5f));
            const unsigned id = static_cast<unsigned>(v.size() - 1);
            mid.emplace(key, id);
            return id;
        };
        std::vector<unsigned> next;
        next.reserve(idx.size() * 4);
        for (std::size_t i = 0; i < idx.size(); i += 3) {
            const unsigned a = idx[i], b = idx[i + 1], c = idx[i + 2];
            const unsigned ab = midpoint(a, b), bc = midpoint(b, c), ca = midpoint(c, a);
            next.insert(next.end(), {a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca});
        }
        idx.swap(next);
    }
    MeshData m;
    m.vertices.resize(v.size() * kF, 0.f);
    for (std::size_t i = 0; i < v.size(); ++i) {
        float* o = &m.vertices[i * kF];
        o[0] = v[i].x; o[1] = v[i].y; o[2] = v[i].z;
        o[3] = v[i].x; o[4] = v[i].y; o[5] = v[i].z;
        o[6] = o[7] = o[8] = 1.f;
    }
    m.indices = std::move(idx);
    return m;
}

Vec3 vpos(const MeshData& m, unsigned i) { const float* p = &m.vertices[static_cast<std::size_t>(i) * kF]; return {p[0], p[1], p[2]}; }
Vec3 vnrm(const MeshData& m, unsigned i) { const float* p = &m.vertices[static_cast<std::size_t>(i) * kF + 3]; return {p[0], p[1], p[2]}; }
Vec2 vuv(const MeshData& m, unsigned i) { const float* p = &m.vertices[static_cast<std::size_t>(i) * kF + 9]; return {p[0], p[1]}; }

float det3(const Vec3& a, const Vec3& b, const Vec3& c) { return dot(a, cross(b, c)); }

/// mask-aware separable box blur of a scalar image (3 passes ~ gaussian)
std::vector<float> maskedBlur(const std::vector<float>& in, const std::vector<std::uint8_t>& mask, int w, int h, int r) {
    std::vector<float> val(in.size()), wt(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) {
        wt[i] = mask[i] ? 1.f : 0.f;
        val[i] = mask[i] ? in[i] : 0.f;
    }
    std::vector<float> tv(in.size()), tw(in.size());
    auto pass = [&](bool horizontal) {
        const int n = horizontal ? w : h, lines = horizontal ? h : w;
        std::vector<double> pv(static_cast<std::size_t>(n) + 1), pw(static_cast<std::size_t>(n) + 1);
        for (int l = 0; l < lines; ++l) {
            auto id = [&](int k) { return horizontal ? static_cast<std::size_t>(l) * w + k : static_cast<std::size_t>(k) * w + l; };
            for (int k = 0; k < n; ++k) {
                pv[k + 1] = pv[k] + val[id(k)];
                pw[k + 1] = pw[k] + wt[id(k)];
            }
            for (int k = 0; k < n; ++k) {
                const int a = std::max(0, k - r), b = std::min(n, k + r + 1);
                tv[id(k)] = static_cast<float>(pv[b] - pv[a]) / static_cast<float>(b - a);
                tw[id(k)] = static_cast<float>(pw[b] - pw[a]) / static_cast<float>(b - a);
            }
        }
        val.swap(tv);
        wt.swap(tw);
    };
    for (int it = 0; it < 3; ++it) {
        pass(true);
        pass(false);
    }
    std::vector<float> out(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) out[i] = wt[i] > 1e-6f ? val[i] / wt[i] : in[i];
    return out;
}

/// periodic value noise (period in lattice cells) for tileable detail maps
float periodicValue(float x, float y, int period, std::uint32_t seed) {
    const int xi = static_cast<int>(std::floor(x)), yi = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(xi), fy = y - static_cast<float>(yi);
    auto lat = [&](int i, int j) {
        const int pi = ((i % period) + period) % period, pj = ((j % period) + period) % period;
        return hash01(static_cast<std::uint32_t>(pi * 73856093) ^ static_cast<std::uint32_t>(pj * 19349663) ^ (seed * 83492791u));
    };
    const float u = fx * fx * (3.f - 2.f * fx), v = fy * fy * (3.f - 2.f * fy);
    const float a = lat(xi, yi), b = lat(xi + 1, yi), c = lat(xi, yi + 1), d = lat(xi + 1, yi + 1);
    return (a + (b - a) * u) + ((c + (d - c) * u) - (a + (b - a) * u)) * v;
}
float periodicFbm(float u, float v, int basePeriod, std::uint32_t seed) {
    float s = 0.f, a = 0.5f, norm = 0.f;
    int period = basePeriod;
    for (int o = 0; o < 5; ++o) {
        s += a * periodicValue(u * static_cast<float>(period), v * static_cast<float>(period), period, seed + static_cast<std::uint32_t>(o) * 131u);
        norm += a;
        a *= 0.55f;
        period *= 2;
    }
    return s / norm;
}

} // namespace

std::size_t scanTriangleCount(const MeshData& m) {
    return m.indices.empty() ? m.vertexCount() / 3 : m.indices.size() / 3;
}

float scanRockRadius(const ScanRockParams& p, const Vec3& d) {
    const RockField f(p);
    return f.radius(normalize(d));
}

Vec2 scanChartUv(const Vec3& dir, int chart) {
    // octahedral map of the chart's hemisphere: the hemisphere fills the diamond, the other
    // hemisphere folds into the corners. Triangles that cross the equator therefore continue
    // just outside the diamond (no clamping, no seam stretch).
    const float y = chart == 0 ? dir.y : -dir.y;
    const float l1 = std::max(std::fabs(dir.x) + std::fabs(y) + std::fabs(dir.z), 1e-6f);
    float px = dir.x / l1, pz = dir.z / l1;
    if (y < 0.f) {
        const float fx = (1.f - std::fabs(pz)) * (px >= 0.f ? 1.f : -1.f);
        const float fz = (1.f - std::fabs(px)) * (pz >= 0.f ? 1.f : -1.f);
        px = fx;
        pz = fz;
    }
    constexpr float kScale = 0.97f; // gutter at the chart border
    return {static_cast<float>(chart) * 0.5f + 0.25f + px * 0.25f * kScale, 0.5f + pz * 0.5f * kScale};
}

MeshData scanUnwrap(const MeshData& in) {
    std::vector<unsigned> idx = in.indices;
    if (idx.empty()) {
        idx.resize(in.vertexCount());
        for (std::size_t i = 0; i < idx.size(); ++i) idx[i] = static_cast<unsigned>(i);
    }
    MeshData out;
    std::unordered_map<std::uint64_t, unsigned> remap;
    std::vector<int> triChart(idx.size() / 3);
    // chart per triangle: by centroid height; a triangle that comes out folded (flipped or
    // stretched across a fold line of the octahedral map) moves to the other chart
    auto uvOf = [&](std::size_t t, int chart, Vec2 (&uv)[3]) {
        for (int k = 0; k < 3; ++k) uv[k] = scanChartUv(normalize(vpos(in, idx[t + static_cast<std::size_t>(k)])), chart);
    };
    auto uvArea = [&](std::size_t t, int chart) {
        Vec2 u[3];
        uvOf(t, chart, u);
        return (u[1].x - u[0].x) * (u[2].y - u[0].y) - (u[2].x - u[0].x) * (u[1].y - u[0].y);
    };
    // stretch: longest UV edge over longest 3D edge (relative to the chart's typical scale)
    auto stretch = [&](std::size_t t, int chart) {
        Vec2 u[3];
        uvOf(t, chart, u);
        float lu = 0.f, lp = 1e-9f;
        for (int k = 0; k < 3; ++k) {
            const int j = (k + 1) % 3;
            lu = std::max(lu, length(u[j] - u[k]));
            lp = std::max(lp, length(vpos(in, idx[t + static_cast<std::size_t>(j)]) - vpos(in, idx[t + static_cast<std::size_t>(k)])));
        }
        return lu / lp;
    };
    double sum[2] = {0.0, 0.0};
    std::vector<float> st;
    for (std::size_t t = 0; t + 2 < idx.size(); t += 3) {
        const Vec3 c = vpos(in, idx[t]) + vpos(in, idx[t + 1]) + vpos(in, idx[t + 2]);
        triChart[t / 3] = c.y >= 0.f ? 0 : 1;
        sum[triChart[t / 3]] += uvArea(t, triChart[t / 3]);
        st.push_back(stretch(t, triChart[t / 3]));
    }
    const float sign[2] = {sum[0] >= 0.0 ? 1.f : -1.f, sum[1] >= 0.0 ? 1.f : -1.f};
    std::vector<float> sorted = st;
    std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2), sorted.end());
    const float maxStretch = 3.f * (sorted.empty() ? 1.f : sorted[sorted.size() / 2]);
    for (std::size_t t = 0; t + 2 < idx.size(); t += 3) {
        const int c = triChart[t / 3];
        auto bad = [&](int ch) { return uvArea(t, ch) * sign[ch] <= 0.f || stretch(t, ch) > maxStretch; };
        if (bad(c) && (!bad(1 - c) || stretch(t, 1 - c) < stretch(t, c))) triChart[t / 3] = 1 - c;
    }
    for (std::size_t t = 0; t + 2 < idx.size(); t += 3) {
        const int chart = triChart[t / 3];
        for (int k = 0; k < 3; ++k) {
            const unsigned src = idx[t + static_cast<std::size_t>(k)];
            const std::uint64_t key = (static_cast<std::uint64_t>(src) << 1) | static_cast<std::uint64_t>(chart);
            auto it = remap.find(key);
            if (it == remap.end()) {
                const unsigned id = static_cast<unsigned>(out.vertexCount());
                out.vertices.insert(out.vertices.end(), in.vertices.begin() + static_cast<std::ptrdiff_t>(src) * kF,
                                    in.vertices.begin() + static_cast<std::ptrdiff_t>(src + 1) * kF);
                const Vec2 uv = scanChartUv(normalize(vpos(in, src)), chart);
                out.vertices[static_cast<std::size_t>(id) * kF + 9] = uv.x;
                out.vertices[static_cast<std::size_t>(id) * kF + 10] = uv.y;
                it = remap.emplace(key, id).first;
            }
            out.indices.push_back(it->second);
        }
    }
    // orientation: the shader's derivative tangent frame wants det(dUV) > 0 on front faces;
    // mirror a chart in u when most of its area comes out flipped
    float area[2] = {0.f, 0.f};
    for (std::size_t t = 0; t + 2 < out.indices.size(); t += 3) {
        const Vec2 a = vuv(out, out.indices[t]), b = vuv(out, out.indices[t + 1]), c = vuv(out, out.indices[t + 2]);
        area[triChart[t / 3]] += (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    }
    std::vector<std::uint8_t> vChart(out.vertexCount(), 0);
    for (std::size_t t = 0; t < out.indices.size(); ++t) vChart[out.indices[t]] = static_cast<std::uint8_t>(triChart[t / 3]);
    for (std::size_t v = 0; v < out.vertexCount(); ++v) {
        const int c = vChart[v];
        if (area[c] < 0.f) {
            float& u = out.vertices[v * kF + 9];
            u = 2.f * (static_cast<float>(c) * 0.5f + 0.25f) - u;
        }
    }
    fuhgl::render::computeSmoothNormals(out); // welds by position: no shading seam at the chart cut
    return out;
}

void dilateImage(ScanImage& img, std::vector<std::uint8_t>& mask, int passes) {
    const int w = img.width, h = img.height, ch = img.channels;
    for (int p = 0; p < passes; ++p) {
        std::vector<std::uint8_t> next = mask;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                if (mask[static_cast<std::size_t>(y) * w + x]) continue;
                int sum[4] = {0, 0, 0, 0}, n = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= w || yy >= h || !mask[static_cast<std::size_t>(yy) * w + xx]) continue;
                        const std::uint8_t* s = img.at(xx, yy);
                        for (int c = 0; c < ch; ++c) sum[c] += s[c];
                        ++n;
                    }
                if (n == 0) continue;
                std::uint8_t* d = img.at(x, y);
                for (int c = 0; c < ch; ++c) d[c] = static_cast<std::uint8_t>(sum[c] / n);
                next[static_cast<std::size_t>(y) * w + x] = 1;
            }
        mask.swap(next);
    }
}

ScanImage delightAlbedo(const ScanImage& captured, const ScanImage& orm, const std::vector<std::uint8_t>& mask,
                        const DelightOptions& opt) {
    const int w = captured.width, h = captured.height;
    const std::size_t n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    std::vector<Vec3> c(n);
    std::vector<float> y(n);
    double meanIn = 0.0;
    std::size_t cnt = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint8_t* s = captured.pixels.data() + i * static_cast<std::size_t>(captured.channels);
        const Vec3 lin(srgbToLinear(s[0]), srgbToLinear(s[1]), srgbToLinear(s[2]));
        if (mask[i]) {
            meanIn += lum(lin);
            ++cnt;
        }
        const float ao = std::max(static_cast<float>(orm.pixels[i * static_cast<std::size_t>(orm.channels)]) / 255.f, 0.2f);
        c[i] = lin / std::pow(ao, opt.aoStrength);
        y[i] = lum(c[i]);
    }
    meanIn = cnt ? meanIn / static_cast<double>(cnt) : 0.0;
    const std::vector<float> yb = maskedBlur(y, mask, w, h, std::max(opt.blurRadius, 1));
    double meanB = 0.0;
    for (std::size_t i = 0; i < n; ++i)
        if (mask[i]) meanB += yb[i];
    meanB = cnt ? meanB / static_cast<double>(cnt) : 1.0;
    double meanOut = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (!mask[i]) continue;
        const float ratio = static_cast<float>(yb[i] / std::max(meanB, 1e-6));
        c[i] = c[i] / std::max(1.f + (ratio - 1.f) * opt.lowFrequency, 0.05f);
        meanOut += lum(c[i]);
    }
    meanOut = cnt ? meanOut / static_cast<double>(cnt) : 1.0;
    const float k = meanOut > 1e-6 ? static_cast<float>(meanIn / meanOut) : 1.f; // keep the mean brightness
    ScanImage out = captured;
    for (std::size_t i = 0; i < n; ++i) {
        if (!mask[i]) continue;
        std::uint8_t* d = out.pixels.data() + i * static_cast<std::size_t>(out.channels);
        d[0] = linearToSrgb(c[i].x * k);
        d[1] = linearToSrgb(c[i].y * k);
        d[2] = linearToSrgb(c[i].z * k);
    }
    return out;
}

ScanImage makeDetailNormal(int size, std::uint32_t seed, float strength) {
    std::vector<float> hgt(static_cast<std::size_t>(size) * size);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size);
            const float pits = periodicFbm(u, v, 8, seed);
            const float grain = periodicValue(u * 64.f, v * 64.f, 64, seed ^ 0x9e37u);
            hgt[static_cast<std::size_t>(y) * size + x] = pits + 0.25f * grain;
        }
    ScanImage img;
    img.resize(size, size, 4);
    const float k = 6.f * strength;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            auto H = [&](int i, int j) { return hgt[static_cast<std::size_t>((j + size) % size) * size + static_cast<std::size_t>((i + size) % size)]; };
            const float dx = (H(x + 1, y) - H(x - 1, y)) * k, dy = (H(x, y + 1) - H(x, y - 1)) * k;
            const Vec3 nrm = normalize(Vec3(-dx, -dy, 1.f));
            std::uint8_t* d = img.at(x, y);
            d[0] = unorm8(nrm.x * 0.5f + 0.5f);
            d[1] = unorm8(nrm.y * 0.5f + 0.5f);
            d[2] = unorm8(nrm.z * 0.5f + 0.5f);
            d[3] = 255;
        }
    return img;
}

ScanImage makeDetailAlbedo(int size, std::uint32_t seed, float contrast) {
    ScanImage img;
    img.resize(size, size, 4);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size);
            const float f = periodicFbm(u, v, 8, seed) - 0.5f;
            const float grain = periodicValue(u * 128.f, v * 128.f, 128, seed ^ 0x51edu) - 0.5f;
            const float g = 0.5f + contrast * (1.4f * f + 0.6f * grain);
            std::uint8_t* d = img.at(x, y);
            d[0] = d[1] = d[2] = unorm8(g);
            d[3] = 255;
        }
    return img;
}

ScanAsset makeScanRock(const ScanRockParams& params) {
    ScanAsset out;
    const RockField field(params);

    // 1. high poly "scan"
    out.high = icosphere(std::max(0, std::min(params.highSubdivisions, 7)));
    float groundY = 1e9f;
    for (std::size_t i = 0; i < out.high.vertexCount(); ++i) {
        float* v = &out.high.vertices[i * kF];
        const Vec3 d(v[0], v[1], v[2]);
        const Vec3 p = field.point(d);
        v[0] = p.x; v[1] = p.y; v[2] = p.z;
        groundY = std::min(groundY, p.y);
    }
    fuhgl::render::computeSmoothNormals(out.high);

    // 2. retopology + LODs (each level from the high poly), 3. unwrap
    const int levels = std::max(1, std::min(params.lodLevels, 8));
    std::size_t budget = std::max<std::size_t>(params.lowTriangles, 24);
    for (int l = 0; l < levels; ++l) {
        fuhgl::render::SimplifyOptions so;
        so.targetTriangles = budget;
        MeshData lod = fuhgl::render::simplifyMesh(out.high, so);
        if (!out.lods.empty() && scanTriangleCount(lod) >= scanTriangleCount(out.lods.back())) break;
        out.lods.push_back(scanUnwrap(lod));
        budget = std::max<std::size_t>(static_cast<std::size_t>(static_cast<float>(budget) * params.lodRatio), 24);
    }

    // 4. bake
    const int H = std::max(16, params.textureHeight), W = 2 * H;
    const std::size_t N = static_cast<std::size_t>(W) * static_cast<std::size_t>(H);
    RadiusTable table;
    table.build(field, 128);
    out.albedo.resize(W, H, 4);
    out.normal.resize(W, H, 4);
    out.orm.resize(W, H, 4);
    std::vector<std::uint8_t> mask(N, 0);
    std::vector<Vec3> truth(N), hitN(N);
    std::vector<float> aoV(N, 1.f);
    // AO ray set: cosine-distributed (Fibonacci) in a +z hemisphere
    const int rays = std::max(1, params.aoRays);
    std::vector<Vec3> rayDirs;
    for (int k = 0; k < rays; ++k) {
        const float r = std::sqrt((static_cast<float>(k) + 0.5f) / static_cast<float>(rays));
        const float phi = 2.399963f * static_cast<float>(k);
        rayDirs.emplace_back(r * std::cos(phi), r * std::sin(phi), std::sqrt(std::max(0.f, 1.f - r * r)));
    }
    const Vec3 keyDir = normalize(Vec3(0.4f, 0.85f, 0.3f));
    const MeshData& low = out.lods.front();
    std::vector<float> light(N, 1.f);
    for (std::size_t t = 0; t + 2 < low.indices.size(); t += 3) {
        const unsigned i0 = low.indices[t], i1 = low.indices[t + 1], i2 = low.indices[t + 2];
        const Vec3 p0 = vpos(low, i0), p1 = vpos(low, i1), p2 = vpos(low, i2);
        const Vec3 n0 = vnrm(low, i0), n1 = vnrm(low, i1), n2 = vnrm(low, i2);
        const Vec2 u0 = vuv(low, i0), u1 = vuv(low, i1), u2 = vuv(low, i2);
        const Vec3 e1 = p1 - p0, e2 = p2 - p0;
        const float du1 = u1.x - u0.x, dv1 = u1.y - u0.y, du2 = u2.x - u0.x, dv2 = u2.y - u0.y;
        const float duvDet = du1 * dv2 - du2 * dv1;
        if (std::fabs(duvDet) < 1e-12f) continue;
        const Vec3 T = normalize((e1 * dv2 - e2 * dv1) / duvDet);
        const Vec3 B = normalize((e2 * du1 - e1 * du2) / duvDet);
        const Vec2 a(u0.x * W, u0.y * H), b(u1.x * W, u1.y * H), c(u2.x * W, u2.y * H);
        const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
        if (std::fabs(area) < 1e-9f) continue;
        const int x0 = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))) - 1);
        const int x1 = std::min(W - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))) + 1);
        const int y0 = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))) - 1);
        const int y1 = std::min(H - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))) + 1);
        for (int py = y0; py <= y1; ++py)
            for (int px = x0; px <= x1; ++px) {
                const float sx = static_cast<float>(px) + 0.5f, sy = static_cast<float>(py) + 0.5f;
                const float w0 = ((b.x - sx) * (c.y - sy) - (c.x - sx) * (b.y - sy)) / area;
                const float w1 = ((c.x - sx) * (a.y - sy) - (a.x - sx) * (c.y - sy)) / area;
                const float w2 = 1.f - w0 - w1;
                const float eps = -0.02f; // slightly conservative: closes cracks between triangles
                if (w0 < eps || w1 < eps || w2 < eps) continue;
                const std::size_t id = static_cast<std::size_t>(py) * W + px;
                if (mask[id]) continue;
                mask[id] = 1;
                const Vec3 P = p0 * w0 + p1 * w1 + p2 * w2;
                const Vec3 Nl = normalize(n0 * w0 + n1 * w1 + n2 * w2);
                const Vec3 d = normalize(P);
                const Vec3 Hp = field.point(d);
                const Vec3 nH = field.normal(d);
                hitN[id] = nH;
                // tangent-space normal in the (non-orthogonal) T, B, N frame of gbuffer.frag
                const float D = det3(T, B, Nl);
                Vec3 ts(0.f, 0.f, 1.f);
                if (std::fabs(D) > 1e-6f) {
                    ts = Vec3(det3(nH, B, Nl), det3(T, nH, Nl), det3(T, B, nH)) / D;
                    ts.z = std::max(ts.z, 0.05f);
                    ts = normalize(ts);
                }
                std::uint8_t* nd = out.normal.at(px, py);
                nd[0] = unorm8(ts.x * 0.5f + 0.5f);
                nd[1] = unorm8(ts.y * 0.5f + 0.5f);
                nd[2] = unorm8(ts.z * 0.5f + 0.5f);
                nd[3] = 255;
                // ambient occlusion against the rock field and the ground plane
                const Vec3 ax = std::fabs(nH.y) < 0.9f ? Vec3(0.f, 1.f, 0.f) : Vec3(1.f, 0.f, 0.f);
                const float rot = hash01(static_cast<std::uint32_t>(id) * 2654435761u) * 6.2831853f;
                const Vec3 ta0 = normalize(cross(ax, nH)), tb0 = cross(nH, ta0);
                const Vec3 ta = ta0 * std::cos(rot) + tb0 * std::sin(rot), tb = cross(nH, ta);
                const float maxDist = 0.7f * params.radius;
                float occ = 0.f;
                for (const Vec3& r : rayDirs) {
                    const Vec3 w = ta * r.x + tb * r.y + nH * r.z;
                    for (int s = 1; s <= 6; ++s) {
                        const float tt = 0.012f * params.radius + maxDist * std::pow(static_cast<float>(s) / 6.f, 1.6f);
                        const Vec3 Q = Hp + w * tt;
                        if (Q.y < groundY - 0.002f || length(Q) < table.sample(normalize(Q)) * 0.997f) {
                            occ += 1.f;
                            break;
                        }
                    }
                }
                const float ao = 1.f - occ / static_cast<float>(rays);
                aoV[id] = ao;
                // ground-truth albedo / roughness
                const Vec3 q = d * 6.f + field.off3;
                const float mott = 0.5f + 0.5f * field.fbm(q, 4);
                const float warm = smoothstepf(-0.3f, 0.5f, field.noise.perlin3(q.x * 0.4f, q.y * 0.4f, q.z * 0.4f));
                Vec3 alb = params.stoneColor * (0.8f + 0.4f * mott);
                alb = alb + (Vec3(0.25f, 0.20f, 0.15f) - alb) * (0.35f * warm);
                const float band = 0.5f + 0.5f * std::sin(Hp.y / std::max(params.radius, 1e-3f) * 31.f + 3.f * mott);
                alb = alb * (0.92f + 0.12f * band);
                const float crack = field.crack(d);
                const float dirt = clamp01(smoothstepf(0.9f, 0.4f, ao) + 0.45f * crack);
                alb = alb + (Vec3(0.10f, 0.085f, 0.07f) - alb) * (0.6f * dirt);
                const float up = smoothstepf(0.25f, 0.85f, nH.y);
                const Vec3 ql = d * 9.f + field.off1;
                const float spots = smoothstepf(0.05f, 0.3f, field.fbm(ql, 3) + (params.lichen - 0.5f) * 0.6f);
                const float lich = clamp01(up * spots * params.lichen * 2.f);
                const Vec3 lc = params.lichenColor * (0.8f + 0.4f * mott);
                alb = alb + (lc - alb) * lich;
                truth[id] = alb;
                const float rough = clamp01(0.8f + 0.1f * (mott - 0.5f) + 0.12f * lich + 0.1f * dirt);
                std::uint8_t* od = out.orm.at(px, py);
                od[0] = unorm8(ao);
                od[1] = unorm8(rough);
                od[2] = 0;
                od[3] = 255;
                // 5. capture light (overcast sky * AO + soft key), normalized below
                light[id] = ao * (0.6f + params.captureKey * std::max(0.f, dot(nH, keyDir))) + 0.08f;
            }
    }
    double meanL = 0.0, meanR = 0.0, meanAo = 0.0;
    std::size_t cnt = 0;
    for (std::size_t i = 0; i < N; ++i)
        if (mask[i]) {
            meanL += light[i];
            meanR += out.orm.pixels[i * 4 + 1] / 255.0;
            meanAo += aoV[i];
            ++cnt;
        }
    if (cnt) {
        meanL /= static_cast<double>(cnt);
        out.meanRoughness = static_cast<float>(meanR / static_cast<double>(cnt));
        out.meanAo = static_cast<float>(meanAo / static_cast<double>(cnt));
    }
    out.captured.resize(W, H, 4);
    for (std::size_t i = 0; i < N; ++i) {
        if (!mask[i]) continue;
        const Vec3 cap = truth[i] * static_cast<float>(light[i] / std::max(meanL, 1e-6));
        std::uint8_t* d = out.captured.pixels.data() + i * 4;
        d[0] = linearToSrgb(cap.x);
        d[1] = linearToSrgb(cap.y);
        d[2] = linearToSrgb(cap.z);
        d[3] = 255;
    }
    const ScanImage delit = delightAlbedo(out.captured, out.orm, mask);
    double eCap = 0.0, eDel = 0.0;
    for (std::size_t i = 0; i < N; ++i) {
        if (!mask[i]) continue;
        const std::uint8_t* c = out.captured.pixels.data() + i * 4;
        const std::uint8_t* d = delit.pixels.data() + i * 4;
        for (int k = 0; k < 3; ++k) {
            const float tv = k == 0 ? truth[i].x : (k == 1 ? truth[i].y : truth[i].z);
            eCap += std::fabs(srgbToLinear(c[k]) - tv);
            eDel += std::fabs(srgbToLinear(d[k]) - tv);
        }
    }
    if (cnt) {
        out.captureError = static_cast<float>(eCap / (3.0 * static_cast<double>(cnt)));
        out.delitError = static_cast<float>(eDel / (3.0 * static_cast<double>(cnt)));
    }
    out.albedo = params.delight ? delit : out.captured;
    // gutters: dilate every map so mips and bilinear taps never reach the empty atlas
    {
        std::vector<std::uint8_t> m = mask;
        dilateImage(out.albedo, m, 8);
        m = mask;
        dilateImage(out.captured, m, 8);
        m = mask;
        dilateImage(out.normal, m, 8);
        m = mask;
        dilateImage(out.orm, m, 8);
    }
    for (std::size_t i = 0; i < N; ++i) // never-covered texels: flat normal, neutral ORM
        if (out.normal.pixels[i * 4 + 3] == 0) {
            std::uint8_t* nd = out.normal.pixels.data() + i * 4;
            nd[0] = nd[1] = 128;
            nd[2] = nd[3] = 255;
            std::uint8_t* od = out.orm.pixels.data() + i * 4;
            od[0] = 255;
            od[1] = unorm8(out.meanRoughness);
            od[2] = 0;
            od[3] = 255;
        }
    return out;
}

} // namespace fuhglgraphics::procedural
