// PA-3a: weathering pass (see weathering.hpp).
//
// Per vertex: welded curvature (convex edges wear, concave crevices collect
// grime) + world-space noise masks for moss, damp streaks, rust and grime
// patches + rules per surface material + soot plumes above fire sources.
#include "fuhglgraphics/procedural/weathering.hpp"
#include "grown_detail.hpp"
#include <fuhglgraphics/math/noise.hpp>

#include <unordered_map>

namespace fuhglgraphics::procedural {
namespace {
using namespace grown;
using fuhgl::math::dot;
using fuhgl::math::Mat4;
using fuhgl::math::Vec4;

Vec3 xformPoint(const Mat4& m, Vec3 p) {
    const Vec4 r = m * Vec4{p.x, p.y, p.z, 1.f};
    return {r.x, r.y, r.z};
}
Vec3 xformDir(const Mat4& m, Vec3 d) {
    const Vec4 r = m * Vec4{d.x, d.y, d.z, 0.f};
    return safeNormalize({r.x, r.y, r.z});
}
float luminance(Vec3 c) { return .3f * c.x + .59f * c.y + .11f * c.z; }

bool validParams(const WeatheringParams& p) {
    if (!inRange(p.age, 0, 1) || !inRange(p.edgeWear, 0, 1) || !inRange(p.grime, 0, 1) || !inRange(p.moss, 0, 1) ||
        !inRange(p.damp, 0, 1) || !inRange(p.rust, 0, 1) || !std::isfinite(p.groundY) || !(p.refine == 0 || inRange(p.refine, .02f, 10.f)))
        return false;
    for (const auto& s : p.soot)
        if (!std::isfinite(s.position.x) || !std::isfinite(s.position.y) || !std::isfinite(s.position.z) || !inRange(s.radius, .05f, 50.f))
            return false;
    return true;
}

/// Mean signed curvature per vertex on the welded surface: > 0 convex, < 0 concave
/// (roughly 1 / radius, clamped to +-1 per neighbor edge).
std::vector<float> weldedCurvature(const MeshData& m) {
    const std::size_t nv = m.vertexCount();
    std::vector<unsigned> group(nv);
    std::unordered_map<std::uint64_t, unsigned> ids;
    ids.reserve(nv);
    for (std::size_t i = 0; i < nv; ++i) {
        const Vec3 p = vpos(m, i);
        const auto q = [](float v) { return static_cast<std::uint64_t>(static_cast<std::int64_t>(std::floor(v * 1000.f + .5f)) & 0x1fffff); };
        const std::uint64_t key = q(p.x) | (q(p.y) << 21) | (q(p.z) << 42);
        const auto it = ids.emplace(key, static_cast<unsigned>(ids.size())).first;
        group[i] = it->second;
    }
    const std::size_t ng = ids.size();
    std::vector<Vec3> gn(ng, Vec3{}), gp(ng, Vec3{});
    for (std::size_t i = 0; i < nv; ++i) { gn[group[i]] = gn[group[i]] + vnrm(m, i); gp[group[i]] = vpos(m, i); }
    for (auto& n : gn) n = safeNormalize(n);
    std::vector<float> sum(ng, 0.f), cnt(ng, 0.f);
    for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3)
        for (int e = 0; e < 3; ++e) {
            const unsigned a = group[m.indices[t + static_cast<std::size_t>(e)]], b = group[m.indices[t + static_cast<std::size_t>((e + 1) % 3)]];
            if (a == b) continue;
            const Vec3 d = gp[b] - gp[a];
            const float len = fuhgl::math::length(d);
            if (len < 1e-6f) continue;
            // Neighbor below the tangent plane of a -> convex at a (and vice versa).
            const float ka = clampf(-2.f * dot(gn[a], d) / (len * len) * .05f, -1, 1);
            const float kb = clampf(2.f * dot(gn[b], d) / (len * len) * .05f, -1, 1);
            sum[a] += ka; cnt[a] += 1;
            sum[b] += kb; cnt[b] += 1;
        }
    std::vector<float> k(nv);
    for (std::size_t i = 0; i < nv; ++i) {
        const unsigned g = group[i];
        float c = cnt[g] > 0 ? sum[g] / cnt[g] : 0.f;
        // Split hard edges: the face normal deviates from the welded normal.
        const float dev = 1.f - clampf(dot(vnrm(m, i), gn[g]), -1, 1);
        c += (c >= 0 ? 1.f : -1.f) * dev * 1.5f;
        k[i] = clampf(c * 4.f, -1, 1);
    }
    return k;
}
}  // namespace

const char* weatherSurfaceName(WeatherSurface s) {
    switch (s) {
    case WeatherSurface::Generic: return "generic";
    case WeatherSurface::Stone: return "stone";
    case WeatherSurface::Wood: return "wood";
    case WeatherSurface::Metal: return "metal";
    case WeatherSurface::Plaster: return "plaster";
    }
    return "unknown";
}

WeatherSurface weatherSurfaceOf(PropMaterial m) {
    switch (m) {
    case PropMaterial::Wood: case PropMaterial::Straw: case PropMaterial::Rope: case PropMaterial::Cardboard:
    case PropMaterial::Leather: case PropMaterial::Cloth: case PropMaterial::Horn:
        return WeatherSurface::Wood;
    case PropMaterial::Iron: case PropMaterial::Steel: case PropMaterial::Bronze:
        return WeatherSurface::Metal;
    case PropMaterial::Stone: case PropMaterial::Marble:
        return WeatherSurface::Stone;
    case PropMaterial::Terracotta: case PropMaterial::Ceramic:
        return WeatherSurface::Plaster;
    default:
        return WeatherSurface::Generic;
    }
}

bool weatherMesh(MeshData& mesh, const WeatheringParams& p, WeatherSurface surface, const Mat4& toWorld, WeatheringStats* stats) {
    if (!validParams(p) || static_cast<int>(surface) < 0 || static_cast<int>(surface) >= kWeatherSurfaceCount) return false;
    if (mesh.vertices.size() % MeshData::kFloatsPerVertex) return false;
    WeatheringStats st;
    if (p.refine > 0 && p.age > 0) refineMesh(mesh, p.refine);
    const std::size_t nv = mesh.vertexCount();
    st.vertices = nv;
    if (p.age <= 0 || nv == 0) { if (stats) *stats = st; return true; }
    const std::vector<float> curv = weldedCurvature(mesh);
    const math::Noise noise(p.seed * 2246822519u + 3266489917u);
    const float A = p.age;
    const bool metal = surface == WeatherSurface::Metal, wood = surface == WeatherSurface::Wood;
    const bool mineral = surface == WeatherSurface::Stone || surface == WeatherSurface::Plaster || surface == WeatherSurface::Generic;
    for (std::size_t i = 0; i < nv; ++i) {
        const Vec3 P = xformPoint(toWorld, vpos(mesh, i));
        const Vec3 N = xformDir(toWorld, vnrm(mesh, i));
        Vec3 c = vcol(mesh, i);
        const Vec3 c0 = c;
        const float k = curv[i];
        const float h = P.y - p.groundY;
        const float n1 = noise.fbm3(P.x * 1.7f, P.y * 1.7f, P.z * 1.7f, 3);        // ~ -0.6..0.6
        const float n2 = noise.perlin3(P.x * 6.f + 5.f, P.y * 6.f, P.z * 6.f - 3.f);   // fine
        // 1. Silver-grey bleaching of old wood, fading of everything else.
        if (wood) c = mix3(c, Vec3{1, 1, 1} * (luminance(c) * .9f + .08f), .55f * A);
        else if (!metal) c = mix3(c, Vec3{1, 1, 1} * luminance(c), .15f * A);
        // 2. Worn convex edges: chipped stone / plaster shows lighter, worn wood lighter
        //    and smoother, metal edges rubbed bright.
        const float wear = A * p.edgeWear * smooth01(.15f, .7f, k) * smooth01(-.25f, .2f, n2 + .1f);
        if (wear > .05f) {
            ++st.worn;
            if (metal) c = mix3(c, Vec3{.62f, .6f, .58f}, wear * .8f);
            else c = mix3(c, c * 1.35f + Vec3{.08f, .07f, .06f}, wear * .85f);
        }
        // 3. Grime: crevices, splash zone near the ground, undersides.
        const float crevice = smooth01(-.1f, -.6f, k);
        const float splash = 1.f - smooth01(0.f, .45f, h);
        const float under = smooth01(-.2f, -.8f, N.y);
        const float grime = A * p.grime * clampf(crevice * .9f + splash * .7f + under * .4f, 0, 1) * (.75f + .5f * n1);
        if (grime > .05f) {
            ++st.grimy;
            c = mix3(c, mul(c, Vec3{.42f, .38f, .33f}), clampf(grime, 0, .85f));
        }
        // 4. Damp: streaks running down vertical faces (noise stretched along y),
        //    rising damp at the foot of walls.
        const float vertical = 1.f - smooth01(.35f, .75f, std::fabs(N.y));
        const float streak = smooth01(.05f, .35f, noise.perlin3(P.x * 3.1f + P.z * 2.3f, P.y * .35f, P.z * 3.1f - P.x * 1.7f));
        const float rising = 1.f - smooth01(.2f, .9f + .4f * n1, h);
        const float damp = A * p.damp * vertical * clampf(streak * .8f + rising * .6f, 0, 1);
        if (damp > .05f && !metal) {
            ++st.damp;
            c = mix3(c, mul(c, Vec3{.55f, .58f, .6f}), clampf(damp, 0, .7f));
        }
        // 5. Moss / lichen: upward or sheltered-damp faces, in noise patches.
        if (!metal) {
            const float up = smooth01(.25f, .8f, N.y);
            const float base = smooth01(.0f, .25f, n1 + .1f) * (wood ? .6f : 1.f);
            const float lichen = smooth01(.35f, .5f, n2) * .5f;
            const float m = A * p.moss * clampf(up * base + rising * vertical * base * .7f + lichen * (mineral ? .35f : .1f), 0, 1);
            if (m > .06f) {
                ++st.mossy;
                const Vec3 moss = mix3(p.mossTint, Vec3{.55f, .56f, .42f}, smooth01(.3f, .55f, n2) * .6f);
                c = mix3(c, mul(moss, Vec3{1, 1, 1} * (.85f + .3f * n2)), clampf(m * 1.2f, 0, .9f));
            }
        }
        // 6. Rust on metal: patches, crevices, runs downward.
        if (metal) {
            const float patch = smooth01(-.3f, .15f, n1) * .9f + crevice * .5f + under * .2f;
            const float run = vertical * smooth01(.1f, .4f, noise.perlin3(P.x * 5.f, P.y * .6f, P.z * 5.f)) * .4f;
            const float r = A * p.rust * clampf(patch + run, 0, 1) * (1.f - wear);
            if (r > .05f) {
                ++st.rusty;
                const Vec3 rust = mix3(Vec3{.43f, .2f, .09f}, Vec3{.6f, .32f, .13f}, smooth01(-.3f, .4f, n2));
                c = mix3(c, rust, clampf(r, 0, .9f));
            }
        }
        // 7. Soot above fire sources: a widening plume, strongest straight above.
        float soot = 0;
        for (const auto& s : p.soot) {
            const Vec3 d = P - s.position;
            if (d.y < -.15f) continue;
            const float horiz = std::sqrt(d.x * d.x + d.z * d.z);
            const float width = .25f + d.y * .45f;
            const float along = 1.f - smooth01(s.radius * .3f, s.radius, d.y);
            soot = std::max(soot, along * (1.f - smooth01(width * .4f, width, horiz)));
        }
        if (soot > .03f) {
            ++st.sooty;
            c = mix3(c, Vec3{.05f, .045f, .04f}, clampf(soot * (.6f + .4f * A), 0, .92f));
        }
        if (c.x != c0.x || c.y != c0.y || c.z != c0.z) setCol(mesh, i, clamp3(c));
    }
    if (stats) *stats = st;
    return true;
}

bool weatherProp(PropAsset& prop, const WeatheringParams& p, const Mat4& placement, WeatheringStats* stats) {
    if (!validParams(p)) return false;
    WeatheringStats total;
    std::uint64_t h = fnvU(prop.contentHash ? prop.contentHash : kFnvBasis, 0x57ea7u);
    for (auto& part : prop.parts) {
        const Mat4 model = placement * fuhgl::math::translate(part.pivot);
        for (auto& lod : part.lods)
            for (std::size_t s = 0; s < lod.slots.size() && s < prop.materials.size(); ++s) {
                const auto& mat = prop.materials[s];
                const bool clean = mat.material == PropMaterial::Flame || mat.material == PropMaterial::Lamp ||
                                   mat.material == PropMaterial::Glass || mat.material == PropMaterial::Wax ||
                                   fuhgl::math::length(mat.emissive) > 1e-4f;
                if (clean) continue;
                WeatheringStats st;
                if (!weatherMesh(lod.slots[s], p, weatherSurfaceOf(mat.material), model, &st)) return false;
                total.vertices += st.vertices; total.worn += st.worn; total.grimy += st.grimy; total.mossy += st.mossy;
                total.damp += st.damp; total.rusty += st.rusty; total.sooty += st.sooty;
                h = fnvMesh(h, lod.slots[s]);
            }
    }
    prop.contentHash = h;
    if (stats) *stats = total;
    return true;
}
}  // namespace fuhglgraphics::procedural
