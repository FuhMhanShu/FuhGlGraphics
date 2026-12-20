// G32 hair: guide strands rooted on the ray-marched scalp, grown with stiffness/comb/gravity
// and SDF collision, cloned into clumped child strands with curls, meshed as tapered ribbons.
// Pure CPU, deterministic per seed.

#include <fuhglgraphics/procedural/hairgen.hpp>

#include <fuhglgraphics/procedural/noise.hpp>
#include <fuhglgraphics/math/vertex_tags.hpp>

#include "human_appearance_internal.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace fuhglgraphics::procedural {

using fuhgl::math::Vec3;
using namespace detail;

void appendMesh(fuhgl::render::MeshData& dst, const fuhgl::render::MeshData& src) {
    const auto base = static_cast<unsigned int>(dst.vertexCount());
    dst.vertices.insert(dst.vertices.end(), src.vertices.begin(), src.vertices.end());
    dst.indices.reserve(dst.indices.size() + src.indices.size());
    for (unsigned int i : src.indices) dst.indices.push_back(base + i);
}

namespace {

struct Ctx {
    const Skeleton* skel;
    Anatomy an;
    Vec3 hc;
    float hh;
};

float field(const Ctx& c, const Vec3& p) { return anatomySdf(*c.skel, c.an, p); }

Vec3 gradient(const Ctx& c, const Vec3& p, float h) {
    const Vec3 g{field(c, {p.x + h, p.y, p.z}) - field(c, {p.x - h, p.y, p.z}),
                 field(c, {p.x, p.y + h, p.z}) - field(c, {p.x, p.y - h, p.z}),
                 field(c, {p.x, p.y, p.z + h}) - field(c, {p.x, p.y, p.z - h})};
    const float l = fuhgl::math::length(g);
    return l > 1e-9f ? g / l : Vec3{0.f, 1.f, 0.f};
}

/// @brief First surface hit on the ray from outside (o + dir*t, t from tMax down to 0).
bool surfaceAlong(const Ctx& c, const Vec3& center, const Vec3& dir, float tMax, Vec3& hit) {
    float t = tMax;
    if (field(c, center + dir * t) < 0.f) return false;
    const float step = 0.01f * c.hh;
    while (t > 0.f && field(c, center + dir * t) > 0.f) t -= step;
    if (t <= 0.f) return false;
    float to = t + step, ti = t;
    for (int it = 0; it < 12; ++it) {
        const float tm = 0.5f * (to + ti);
        if (field(c, center + dir * tm) > 0.f) to = tm; else ti = tm;
    }
    hit = center + dir * to;
    return true;
}

/// @brief Pushes p out of the body to at least `clear` above the surface.
void collide(const Ctx& c, Vec3& p, float clear) {
    for (int it = 0; it < 6; ++it) {
        const float d = field(c, p);
        if (d >= clear) return;
        p += gradient(c, p, 0.003f * c.hh) * (clear - d);
    }
}

/// Build a stable vector perpendicular to the strand tangent, including the
/// case where the preferred direction is almost parallel to the tangent.
Vec3 perpendicular(const Vec3& tangent, const Vec3& preferred) {
    Vec3 side = fuhgl::math::cross(tangent, preferred);
    if (fuhgl::math::length(side) < 1e-5f) {
        const Vec3 axis = std::fabs(tangent.y) < 0.9f ? Vec3{0.f, 1.f, 0.f} : Vec3{1.f, 0.f, 0.f};
        side = fuhgl::math::cross(tangent, axis);
    }
    return fuhgl::math::normalize(side);
}

struct Strand {
    std::vector<Vec3> pts;
    Vec3 color;
    float width;
};

void ribbon(fuhgl::render::MeshData& m, const Strand& s, const Vec3& hc) {
    const std::size_t n = s.pts.size();
    if (n < 2) return;
    const auto base = static_cast<unsigned int>(m.vertexCount());
    for (std::size_t i = 0; i < n; ++i) {
        const Vec3 p = s.pts[i];
        const Vec3 delta = s.pts[std::min(n - 1, i + 1)] - s.pts[i == 0 ? 0 : i - 1];
        const Vec3 t = fuhgl::math::length(delta) > 1e-6f
                           ? fuhgl::math::normalize(delta) : Vec3{0.f, -1.f, 0.f};
        Vec3 out = p - hc;                                          // volume-like hair normal,
        if (out.y < 0.f) out.y *= 0.3f;                             // hanging hair faces sideways
        out = fuhgl::math::normalize(out);
        const Vec3 side = perpendicular(t, out);
        // Use the actual ribbon plane normal, oriented away from the head.
        Vec3 normal = fuhgl::math::cross(side, t);
        if (fuhgl::math::dot(normal, out) < 0.f) normal = normal * -1.f;
        const float u = static_cast<float>(i) / static_cast<float>(n - 1);
        const float w = s.width * (1.f - 0.92f * u * u);            // tapers to a point (no cut ends)
        const Vec3 col = s.color * (0.78f + 0.24f * u);             // darker roots, lighter tips
        for (int k = 0; k < 2; ++k) {
            const Vec3 v = p + side * ((k == 0 ? -0.5f : 0.5f) * w);
            m.vertices.insert(m.vertices.end(), {v.x, v.y, v.z, normal.x, normal.y, normal.z, col.x, col.y, col.z,
                                                  static_cast<float>(k) + math::kHairUvTag, u}); // P6 tag
        }
    }
    for (std::size_t i = 0; i + 1 < n; ++i) {
        const unsigned int a = base + static_cast<unsigned int>(2 * i);
        // both windings: visible from either side (no backface holes)
        m.indices.insert(m.indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2,
                                           a, a + 2, a + 1, a + 1, a + 2, a + 3});
    }
}

} // namespace

fuhgl::render::MeshData generateHair(const Skeleton& skel, const HumanBlueprint& bp,
                                     const HumanLook& look, const Anatomy& an, const HairParams& hp,
                                     unsigned seed) {
    fuhgl::render::MeshData mesh;
    int head = -1;
    for (int i = 0; i < static_cast<int>(skel.nodes.size()); ++i)
        if (skel.nodes[i].name == "head") head = i;
    if (head < 0 || !skel.finalized() || hp.strands <= 0 || look.hairDensity <= 0.f) return mesh;
    Ctx c{&skel, an, skel.worldPos(head), bp.headHeight};
    c.an.woundDepth = 0.f; // hair roots on the scalp, not inside pits
    const float H = bp.stature;
    const Noise nz(seed ^ 0x4A1Bu);
    const bool longHair = bp.hair == HairStyle::Long;
    const bool bald = bp.hair == HairStyle::Bald;
    const float age = bp.age;
    const float grown = fuhgl::math::smoothstep(0.f, 12.f, age);

    // style -> length / width / gravity / comb
    float L = hp.length >= 0.f ? hp.length : bp.hairLength;
    if (L < 0.f) {
        if (age < 2.f) L = 0.012f + 0.01f * age;
        else if (bald) L = 0.02f;
        else if (longHair) L = (0.22f + 0.2f * hash01(seed, 1u)) * lerpF(0.55f, 1.f, grown) * (1.f - 0.3f * bp.elderly);
        else L = (0.045f + 0.03f * hash01(seed, 2u)) * lerpF(0.7f, 1.f, grown);
    }
    const float curl = hp.curl >= 0.f ? clamp01(hp.curl) : bp.hairCurl >= 0.f ? bp.hairCurl :
                       (hash01(seed, 3u) < 0.25f ? 0.4f + 0.5f * hash01(seed, 4u)
                                                 : 0.12f + 0.22f * hash01(seed, 4u));
    const float sc = H / 1.7f;                         // body scale
    const float vol = clamp01(bp.hairVolume);
    const float width = hp.width > 0.f ? hp.width : (longHair ? 0.0058f : 0.0042f) * sc;
    const int segs = longHair ? 16 : 7;
    const float clear = 0.004f * sc;
    const float partX = longHair ? 0.f : (hash01(seed, 5u) < 0.5f ? -0.12f : 0.12f); // part line
    // short cuts: 0 swept back, 1 side part swept across, 2 textured / tousled on top
    const int cut = longHair ? 0 : std::min(2, static_cast<int>(hash01(seed, 40u) * 3.f));
    // waves: a lock-wide S-curve (all strands of a lock sway together); ringlets: only for
    // curl > 0.35, also lock-coherent (a helix around the lock, not noise on every strand)
    const float waveAmp = (longHair ? 0.004f + 0.02f * curl : 0.002f + 0.006f * curl) * sc;
    const float ringR = clamp01((curl - 0.35f) / 0.65f) * (longHair ? 0.012f : 0.005f) * sc;
    const float turnsPerM = longHair ? 10.f + 25.f * curl : 18.f + 20.f * curl;

    const auto inScalp = [&](const Vec3& q) { return scalpMargin(bp, q) > 0.f; };

    // keep-out box in front of the face: strands there are pushed sideways (hair frames the
    // face instead of hanging over the eyes)
    const auto keepFaceFree = [&](Vec3& p) {
        const Vec3 q = (p - c.hc) / c.hh;
        if (q.z > 0.12f && q.y < 0.2f && q.y > -0.5f && std::fabs(q.x) < 0.33f) { // eyes + brows free
            const float sx = q.x >= 0.f ? 1.f : -1.f;
            const float jit = 0.5f + 0.5f * std::sin(p.y * 917.f + p.z * 613.f); // no flat sheet
            p.x = c.hc.x + sx * (0.33f + 0.05f * jit) * c.hh;
        }
    };
    // zombie / thin hair: density + missing patches
    const float density = clamp01(look.hairDensity);
    const int strandBudget = static_cast<int>(hp.strands * (age < 2.f ? 0.5f : 1.f));
    const int wisps = !bald && age >= 2.f ? strandBudget / 6 : 0;
    const int unders = !bald && age >= 2.f ? strandBudget / 6 : 0; // dense short undercoat: no bare scalp between locks
    const int mainBudget = strandBudget - wisps - unders;
    const int children = std::max(1, std::min(hp.strandsPerClump, mainBudget));
    const int guides = (mainBudget + children - 1) / children;
    const float golden = 2.39996323f;
    std::vector<Strand> strands;
    for (int g = 0; g < guides; ++g) {
        // Fibonacci directions over the upper/back hemisphere of the head
        const float y = 1.f - 1.6f * (static_cast<float>(g) + 0.5f) / guides; // 1 .. -0.6
        const float r = std::sqrt(std::fmax(0.f, 1.f - y * y));
        const Vec3 d{r * std::cos(golden * g), y, r * std::sin(golden * g)};
        Vec3 root;
        if (!surfaceAlong(c, c.hc, d, 0.9f * c.hh, root)) continue;
        const Vec3 q = (root - c.hc) / c.hh;
        if (!inScalp(q)) continue;
        if (hash01(seed, 100u + g) > density) continue;
        if (look.rot > 0.f && nz.simplex3(q.x * 4.f, q.y * 4.f, q.z * 4.f) > 0.75f - 0.6f * look.rot) continue; // bald patches
        // grow the guide
        Vec3 n = gradient(c, root, 0.003f * c.hh);
        Vec3 comb;
        const float gHash = hash01(seed, 41000u + static_cast<unsigned>(g));
        // side-part fringe: hugs the forehead curve (no stiff visor sticking out over the face)
        const float fringeW = !longHair && cut == 1 ? fuhgl::math::smoothstep(-0.05f, 0.3f, q.z) *
                                                       fuhgl::math::smoothstep(0.08f, 0.3f, q.y) : 0.f;
        // long hair: center part in front; at the sides it sweeps back around the face, at the
        // back it falls straight down and closes over the nape (no gap between the two halves)
        if (longHair) {
            const float sx = q.x >= 0.f ? 1.f : -1.f;
            const float frontW = clamp01(q.z * 3.f);
            const float backW = 1.f - fuhgl::math::smoothstep(-0.25f, 0.f, q.z);
            const float side = sx * (0.25f + 0.5f * frontW) * (1.f - backW) - sx * 0.12f * backW *
                               fuhgl::math::smoothstep(0.f, 0.12f, std::fabs(q.x));
            comb = Vec3{side, -0.8f, -0.3f - 0.7f * frontW};
        } else if (cut == 1) { // side part: the top sweeps across and slightly forward
            const float fw = fuhgl::math::smoothstep(-0.05f, 0.3f, q.z) * fuhgl::math::smoothstep(0.08f, 0.3f, q.y);
            comb = Vec3{(q.x >= partX ? 0.6f : -0.6f), -0.25f, -1.f};
            comb = fuhgl::math::normalize(comb) * (1.f - fw) +
                   fuhgl::math::normalize(Vec3{(q.x >= partX ? 0.7f : -0.5f), -0.6f, 0.45f}) * fw;
        } else if (cut == 2) { // textured: tousled directions on top, short and tidy at the sides
            const float top = fuhgl::math::smoothstep(0.1f, 0.3f, q.y);
            comb = Vec3{(q.x >= partX ? 0.6f : -0.6f), -0.25f, -1.f};
            comb = fuhgl::math::normalize(comb) * (1.f - 0.5f * top) +
                   fuhgl::math::normalize(Vec3{(gHash - 0.5f) * 1.6f, -0.3f, 0.3f - 0.9f * hash01(seed, 41500u + g)}) * (0.5f * top);
        } else comb = Vec3{(q.x >= partX ? 0.6f : -0.6f), -0.25f, -1.f}; // away from the part, back
        if (age < 2.f || bald) comb = Vec3{0.f, -0.6f, -0.4f};
        comb = fuhgl::math::normalize(comb);
        std::vector<Vec3> gp{root};
        Vec3 dir = fuhgl::math::normalize(n * (longHair ? 0.35f + 0.35f * vol : 0.12f + 0.1f * vol) + comb); // lift, then lie down
        // short styles: short back and sides, longer swept-back top (most short cuts);
        // long hair: layers (shorter around the face) and a longer centre back
        float Lg = L;
        if (!longHair && !bald && age >= 2.f) {
            const float topW = fuhgl::math::smoothstep(0.12f, 0.32f, q.y) *
                               fuhgl::math::smoothstep(-0.32f, -0.12f, q.z) *
                               (1.f - fuhgl::math::smoothstep(0.24f, 0.34f, std::fabs(q.x)));
            Lg = L * lerpF(0.35f, cut == 2 ? 1.35f : 1.35f, topW);
        } else if (longHair) {
            const float frontW = clamp01(q.z * 3.f);
            Lg = L * (1.f - 0.28f * frontW + 0.08f * (1.f - clamp01(std::fabs(q.x) / 0.3f))) *
                 (0.92f + 0.16f * gHash);
        }
        const float seg = Lg / segs;
        const float wavePh = kTwoPi * hash01(seed, 42000u + static_cast<unsigned>(g));
        const float waveFq = 1.4f + 1.6f * hash01(seed, 43000u + static_cast<unsigned>(g));
        Vec3 p = root;
        for (int k = 1; k <= segs; ++k) {
            const float t = static_cast<float>(k) / segs;
            const Vec3 nn = gradient(c, p, 0.003f * c.hh);
            Vec3 want = comb + Vec3{0.f, -1.f, 0.f} * (longHair ? 1.6f * t : 0.3f);
            if (!longHair) {
                want = want - nn * ((0.5f + 0.5f * fringeW) * fuhgl::math::dot(want, nn)); // lie on the scalp
                want = want - nn * (0.45f * fringeW);                                       // and cling to it
            }
            else if (t < 0.3f) want = want + nn * (vol * 0.9f * (1.f - t / 0.3f));  // root lift = volume
            dir = fuhgl::math::normalize(dir * 0.55f + fuhgl::math::normalize(want) * 0.45f);
            p += dir * seg;
            keepFaceFree(p); // then collide: the sideways push must not end inside the cheekbones
            collide(c, p, clear * (1.f + (longHair ? 0.7f + 1.6f * vol * std::sin(3.14159f * std::fmin(1.f, t * 2.2f)) : 0.7f) * t));
            gp.push_back(p);
        }
        // lock-wide wave (offset only: it is not fed back into the growth)
        if (waveAmp > 0.f && gp.size() > 2) {
            const Vec3 tg = fuhgl::math::normalize(gp.back() - gp.front());
            const Vec3 sideW = perpendicular(tg, n);
            for (std::size_t k = 2; k < gp.size(); ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(gp.size() - 1);
                gp[k] += sideW * (waveAmp * t * std::sin(wavePh + waveFq * kTwoPi * t));
                collide(c, gp[k], clear);
            }
        }
        // children around the guide: clumped toward the tip, curls, per-strand tint
        Vec3 t0 = fuhgl::math::normalize(gp[1] - gp[0]);
        Vec3 b1 = perpendicular(t0, n);
        Vec3 b2 = fuhgl::math::cross(t0, b1);
        const float spread = (longHair ? 0.016f : 0.010f) * (H / 1.7f);
        for (int ch = 0; ch < children && g * children + ch < mainBudget; ++ch) {
            const unsigned hk = 1000u + static_cast<unsigned>(g * 31 + ch);
            const float a = kTwoPi * hash01(seed, hk);
            const float rr = spread * std::sqrt(hash01(seed, hk + 7u));
            const Vec3 off = (b1 * std::cos(a) + b2 * std::sin(a)) * rr;
            // Each child is rooted on the scalp rather than merely offset from
            // the guide. Discard roots outside the shared hairline; no stray
            // rectangular ribbons on forehead/ears.
            const Vec3 rootDirection = fuhgl::math::normalize(root + off - c.hc);
            Vec3 childRoot;
            if (!surfaceAlong(c, c.hc, rootDirection, 0.9f * c.hh, childRoot)) continue;
            const Vec3 childQ = (childRoot - c.hc) / c.hh;
            if (!inScalp(childQ)) continue;
            if (look.rot > 0.f && nz.simplex3(childQ.x * 4.f, childQ.y * 4.f, childQ.z * 4.f) >
                0.75f - 0.6f * look.rot) continue;
            const Vec3 rootOffset = childRoot - root;
            const float lockPhase = kTwoPi * hash01(seed, 44000u + static_cast<unsigned>(g));
            const float phase = lockPhase + 0.9f * (hash01(seed, hk + 13u) - 0.5f); // ringlets share a phase
            Strand s;
            s.width = width * (0.8f + 0.4f * hash01(seed, hk + 17u));
            const float tint = 0.86f + 0.22f * hash01(seed, 20000u + g) + 0.08f * hash01(seed, hk + 19u); // coherent lock tint
            s.color = Vec3{clamp01(look.hair.x * tint), clamp01(look.hair.y * tint), clamp01(look.hair.z * tint)};
            const float lenF = 0.85f + 0.3f * hash01(seed, hk + 23u);
            for (std::size_t k = 0; k < gp.size(); ++k) {
                const float t = static_cast<float>(k) / (gp.size() - 1);
                if (t > lenF) break;
                const float conv = 1.f - clamp01(hp.clump) * std::pow(t, 0.9f);
                Vec3 cp = gp[k] + rootOffset * conv;
                if (ringR > 0.f) {
                    const float ang = phase + kTwoPi * turnsPerM * Lg * t;
                    cp += (b1 * std::cos(ang) + b2 * std::sin(ang)) * (ringR * t);
                }
                if (k > 0) {
                    keepFaceFree(cp);
                    collide(c, cp, clear);
                } else cp = childRoot; // roots onto the scalp, the rest above it
                s.pts.push_back(cp);
            }
            strands.push_back(std::move(s));
        }
    }

    // undercoat: short strands lying on the whole scalp (hidden under the locks), so the dark
    // scalp layer never shows through as dots between them
    for (int g = 0; g < unders; ++g) {
        const float y = 1.f - 1.6f * (static_cast<float>(g) + 0.5f) / static_cast<float>(unders);
        const float r = std::sqrt(std::fmax(0.f, 1.f - y * y));
        const float ang = golden * static_cast<float>(g) + 1.3f;
        const Vec3 d{r * std::cos(ang), y, r * std::sin(ang)};
        Vec3 root;
        if (!surfaceAlong(c, c.hc, d, 0.9f * c.hh, root)) continue;
        const Vec3 q = (root - c.hc) / c.hh;
        if (!inScalp(q)) continue;
        if (hash01(seed, 50000u + static_cast<unsigned>(g)) > density) continue;
        if (look.rot > 0.f && nz.simplex3(q.x * 4.f, q.y * 4.f, q.z * 4.f) > 0.75f - 0.6f * look.rot) continue;
        const Vec3 nn = gradient(c, root, 0.003f * c.hh);
        Vec3 comb = longHair ? Vec3{0.f, -0.7f, -0.35f} : Vec3{(q.x >= partX ? 0.6f : -0.6f), -0.25f, -1.f};
        comb = fuhgl::math::normalize(comb - nn * fuhgl::math::dot(comb, nn));
        Strand s;
        s.width = width * 1.3f;
        s.color = look.hair * (0.82f + 0.2f * hash01(seed, 51000u + static_cast<unsigned>(g)));
        const float ul = (longHair ? 0.03f : 0.014f + 0.012f * hash01(seed, 52000u + static_cast<unsigned>(g))) * sc;
        Vec3 p = root, dir = fuhgl::math::normalize(nn * 0.3f + comb);
        s.pts.push_back(p);
        for (int k = 1; k <= 4; ++k) {
            dir = fuhgl::math::normalize(dir * 0.7f + comb * 0.3f);
            p += dir * (ul / 4.f);
            collide(c, p, clear * 0.9f);
            s.pts.push_back(p);
        }
        strands.push_back(std::move(s));
    }

    // hairline: fine, short wisps in a band around the hairline (a real hairline is a soft
    // gradient of thinner, shorter hairs, not a cut edge where the long strands start)
    if (!bald && age >= 2.f) {
        for (int g = 0; g < wisps; ++g) {
            const float y = 1.f - 1.4f * (static_cast<float>(g) + 0.5f) / static_cast<float>(wisps);
            const float r = std::sqrt(std::fmax(0.f, 1.f - y * y));
            const float ang = 2.39996323f * static_cast<float>(g) + 0.7f;
            const Vec3 d{r * std::cos(ang), y, r * std::sin(ang)};
            Vec3 root;
            if (!surfaceAlong(c, c.hc, d, 0.9f * c.hh, root)) continue;
            const Vec3 q = (root - c.hc) / c.hh;
            if (q.z < -0.05f) continue; // front and temples only
            // just outside / at the hairline: lower density further out
            const Vec3 qIn = q + Vec3{0.f, 0.035f, 0.f};
            if (inScalp(q) || !inScalp(qIn)) continue;
            const Vec3 qOut = q + Vec3{0.f, 0.018f, 0.f};
            if (!inScalp(qOut) && hash01(seed, 30000u + static_cast<unsigned>(g)) > 0.4f) continue;
            if (hash01(seed, 31000u + static_cast<unsigned>(g)) > density) continue;
            if (look.rot > 0.f && nz.simplex3(q.x * 4.f, q.y * 4.f, q.z * 4.f) >
                0.75f - 0.6f * look.rot) continue;
            const Vec3 nn = gradient(c, root, 0.003f * c.hh);
            Vec3 comb = longHair ? Vec3{(q.x >= 0.f ? 1.f : -1.f) * 0.5f, 0.2f, -0.8f} : Vec3{0.f, 0.35f, -1.f};
            comb = fuhgl::math::normalize(comb - nn * fuhgl::math::dot(comb, nn));
            Strand s;
            s.width = width * 0.55f;
            s.color = look.hair * (0.9f + 0.2f * hash01(seed, 32000u + static_cast<unsigned>(g)));
            const float wl = (0.012f + 0.02f * hash01(seed, 33000u + static_cast<unsigned>(g))) * (H / 1.7f);
            Vec3 p = root, dir = fuhgl::math::normalize(nn * 0.25f + comb);
            s.pts.push_back(p);
            for (int k = 1; k <= 4; ++k) {
                dir = fuhgl::math::normalize(dir * 0.7f + comb * 0.3f);
                p += dir * (wl / 4.f);
                collide(c, p, 0.5f * clear);
                s.pts.push_back(p);
            }
            strands.push_back(std::move(s));
        }
    }

    // full beard: short strands on the lower face growing down/forward
    if (hp.beard && bp.facialHair >= 0.99f && look.facialHair > 0.f) {
        const int n = 260;
        for (int g = 0; g < n; ++g) {
            const float qx = -0.28f + 0.56f * hash01(seed, 5000u + g);
            const float qy = -0.46f + 0.36f * hash01(seed, 6000u + g);
            Vec3 root;
            const Vec3 o = c.hc + Vec3{qx, qy, 0.f} * c.hh;
            if (!surfaceAlong(c, o, {0.f, 0.f, 1.f}, 0.8f * c.hh, root)) continue;
            const Vec3 q = (root - c.hc) / c.hh;
            const bool lips = std::fabs(q.x) < 0.1f && q.y > -0.365f && q.y < -0.265f;
            if (lips || q.z < 0.f || hash01(seed, 7000u + g) > density) continue;
            const Vec3 nn = gradient(c, root, 0.003f * c.hh);
            Strand s;
            s.width = 0.004f * (H / 1.7f);
            s.color = look.hair * (0.8f + 0.3f * hash01(seed, 8000u + g));
            Vec3 p = root, dir = fuhgl::math::normalize(nn * 0.5f + Vec3{0.f, -1.f, 0.3f});
            const float bl = 0.022f + 0.012f * hash01(seed, 9000u + g);
            s.pts.push_back(p);
            for (int k = 1; k <= 4; ++k) {
                p += dir * (bl / 4.f);
                collide(c, p, clear);
                s.pts.push_back(p);
            }
            strands.push_back(std::move(s));
        }
    }

    for (const Strand& s : strands) ribbon(mesh, s, c.hc);
    return mesh;
}

} // namespace fuhglgraphics::procedural
