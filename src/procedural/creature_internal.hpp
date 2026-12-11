#pragma once

// Internal helpers shared by the G32 creature pipeline (creaturegen.cpp) and the human
// generator (humangen.cpp): primitive SDFs, worley cells, HSV conversion, the zombie wound
// mask and the cylindrical body frame used for uv unwrapping / texture baking.

#include <fuhglgraphics/procedural/creature.hpp>
#include <fuhglgraphics/procedural/creaturegen.hpp>
#include <fuhglgraphics/procedural/noise.hpp>
#include <fuhglgraphics/procedural/sdf.hpp>

#include <cmath>
#include <cstdint>

namespace fuhglgraphics::procedural::detail {

using fuhgl::math::Vec3;

constexpr float kTwoPi = 2.f * fuhgl::math::kPi;

inline float clamp01(float v) { return fuhgl::math::clamp(v, 0.f, 1.f); }
inline float lerpF(float a, float b, float t) { return a + (b - a) * t; }

/// @brief smooth-min that degrades to a hard min for k ~ 0 (sdf::smoothMin divides by k).
inline float sminK(float a, float b, float k) {
    return k > 1e-6f ? sdf::smoothMin(a, b, k) : std::fmin(a, b);
}

/// @brief Tapered capsule SDF: segment a->b, radius lerp ra->rb.
inline float capsuleSdf(const Vec3& p, const Vec3& a, const Vec3& b, float ra, float rb) {
    const Vec3 ab = b - a;
    const float l2 = fuhgl::math::dot(ab, ab);
    const float t = l2 > 1e-9f ? fuhgl::math::clamp(fuhgl::math::dot(p - a, ab) / l2, 0.f, 1.f) : 0.f;
    const float r = ra + (rb - ra) * t;
    return fuhgl::math::length((p - a) - ab * t) - r;
}

/// @brief Approximate ellipsoid SDF centered at c with radii r*ell (scaled-sphere estimate).
inline float ellipsoidSdf(const Vec3& p, const Vec3& c, float r, const Vec3& ell) {
    const Vec3 q{(p.x - c.x) / (r * ell.x), (p.y - c.y) / (r * ell.y), (p.z - c.z) / (r * ell.z)};
    const float m = std::fmin(ell.x, std::fmin(ell.y, ell.z));
    return (fuhgl::math::length(q) - 1.f) * r * m;
}

inline float primDistance(const Skeleton::Prim& prim, const Vec3& p) {
    return prim.capsule ? capsuleSdf(p, prim.a, prim.b, prim.ra, prim.rb)
                        : ellipsoidSdf(p, prim.a, prim.ra, prim.ell);
}

/// @brief Exact tissue primitive profile used by both anatomy meshing and wound shading.
/// The smooth-ended fusiform profile preserves the tendon radius at each attachment.
inline float tissueDistance(const Skeleton::Prim& prim, const Vec3& p) {
    if (!prim.capsule) return ellipsoidSdf(p, prim.a, prim.ra, prim.ell);
    const Vec3 ab = prim.b - prim.a;
    const float l2 = fuhgl::math::dot(ab, ab);
    const float t = l2 > 1e-12f ? fuhgl::math::clamp(fuhgl::math::dot(p - prim.a, ab) / l2, 0.f, 1.f) : 0.f;
    const float sn = std::fmax(0.f, std::sin(fuhgl::math::kPi * t));
    const float profile = prim.tendon + (1.f - prim.tendon) * sn * sn * (3.f - 2.f * sn);
    return fuhgl::math::length((p - prim.a) - ab * t) - (prim.ra + (prim.rb - prim.ra) * t) * profile;
}

inline bool anatomicalBone(const Skeleton::Prim& prim) {
    return prim.layer == TissueLayer::Skeletal || prim.layer == TissueLayer::DeepBone;
}

/// @brief The existing mouth slit becomes an anatomical cut when its
/// late-carve flag is enabled by zombie face wasting. It is not a counted
/// large wound and does not add a joint or change morph topology.
inline bool anatomicalMouthCut(const Skeleton& s, const Skeleton::Prim& prim) {
    return prim.lateCarve && prim.carve && s.nodes[prim.node].name == "mouthSlit";
}

/// @brief Shared ragged wound field, so the colored rim follows the cut geometry.
inline float openWoundDistance(const Skeleton::Prim& prim, const Vec3& p, const Noise& noise) {
    const float frequency = 2.5f / prim.ra;
    return ellipsoidSdf(p, prim.a, prim.ra, prim.ell) +
           0.22f * prim.ra * noise.fbm3(p.x * frequency + 5.1f, p.y * frequency,
                                       p.z * frequency - 2.3f, 3, Noise::Base::Simplex);
}

/// @brief Anatomical wound cutters in metres. All channels share a coarse tear
/// silhouette; fine serrations affect primarily skin, not the underlying bone.
/// Positive offsets shrink a cutter, negative offsets retract tissue farther.
struct WoundCuts {
    float skin, fat, muscle, tendon, flap;
};

inline WoundCuts anatomicalWoundCuts(const Skeleton::Prim& prim, const Vec3& p,
                                     const Noise& noise, float decay) {
    const Vec3 q = (p - prim.a) / prim.ra;
    const float coarse = openWoundDistance(prim, p, noise);
    const float serration = noise.simplex3(q.x * 7.f + 4.1f, q.y * 7.f, q.z * 7.f - 2.7f);
    const float skin = coarse + 0.075f * prim.ra * serration;
    // Fat forms a broken shelf under the skin; the muscle belly progressively
    // retracts behind it. Tendon attachments resist retraction and stay narrow.
    const float fat = coarse + prim.ra * (lerpF(0.16f, 0.045f, decay) + 0.035f * serration);
    const float muscle = coarse + prim.ra * (lerpF(0.45f, -0.035f, decay) + 0.025f * serration);
    const float tendon = muscle + prim.ra * lerpF(0.08f, 0.23f, decay);
    // Evaluate lobes on the ellipsoid direction, not on a noisy volume.
    // Each lobe extends continuously from an existing edge into the opening.
    const Vec3 scaled{q.x / prim.ell.x, q.y / prim.ell.y, q.z / prim.ell.z};
    const Vec3 radial = fuhgl::math::length(scaled) > 1e-5f
                            ? fuhgl::math::normalize(scaled) : Vec3{0.f, 1.f, 0.f};
    const float lobe = noise.simplex3(radial.x * 2.2f + 3.f, radial.y * 2.2f,
                                      radial.z * 2.2f - 6.f) + 0.12f * radial.y;
    const float reach = prim.ra * lerpF(0.06f, 0.34f, decay) *
                        fuhgl::math::smoothstep(-0.02f, 0.43f, lobe);
    return {skin, fat, muscle, tendon, skin + reach};
}

/// @brief A thin skin sheet anchored to the uncut rim. Its free end
/// curls inward and tapers; the entire sheet remains inside the intact body.
/// The two cut distances are continuous even where multiple wounds overlap.
inline float woundFlapDistance(float intact, float skinCut, float flapCut) {
    const float reach = std::fmax(0.f, flapCut - skinCut);
    if (reach < 1e-6f) return 1e9f;
    const float progress = clamp01(-skinCut / reach);
    const float fold = 0.42f * reach * progress * progress;
    const float halfThickness = reach * lerpF(0.26f, 0.10f, progress);
    const float sheet = std::fabs(intact + fold + halfThickness) - halfThickness;
    return std::fmax(sheet, -flapCut);
}

/// @brief Distance along the real posed muscle axis, and its visible tendon
/// fraction. Only tapered muscle capsules have tendon attachments.
inline float muscleAxialPosition(const Skeleton::Prim& prim, const Vec3& p) {
    const Vec3 axis = prim.b - prim.a;
    const float lengthSquared = fuhgl::math::dot(axis, axis);
    return lengthSquared > 1e-12f ? clamp01(fuhgl::math::dot(p - prim.a, axis) / lengthSquared) : 0.5f;
}

inline float muscleTendonWeight(const Skeleton::Prim& prim, const Vec3& p) {
    if (prim.layer != TissueLayer::Muscle || !prim.capsule || prim.tendon >= 0.99f) return 0.f;
    const float t = muscleAxialPosition(prim, p);
    return clamp01(fuhgl::math::smoothstep(0.18f, 0.035f, std::fmin(t, 1.f - t)) *
                   (1.f - prim.tendon) * 1.4f);
}

/// @brief Restrict the existing fusiform muscle to its attachment zones. This
/// creates no new anatomy: it only retains a subset of the original tissue.
inline float muscleTendonDistance(const Skeleton::Prim& prim, const Vec3& p, float tissueSdf) {
    if (prim.layer != TissueLayer::Muscle || !prim.capsule || prim.tendon >= 0.85f) return 1e9f;
    const float t = muscleAxialPosition(prim, p);
    const float length = fuhgl::math::length(prim.b - prim.a);
    return std::fmax(tissueSdf, (std::fmin(t, 1.f - t) - 0.16f) * length);
}

/// @brief Fine residual muscle fibres aligned with the actual posed
/// capsule axis. Restrict every fibre to its original muscle volume so
/// nothing is added outside the intact anatomy or across unrelated muscles.
inline float frayedMuscleDistance(const Skeleton::Prim& prim, const Vec3& p,
                                  float original, float muscleCut, float decay,
                                  const Noise& noise) {
    if (!prim.capsule || prim.layer != TissueLayer::Muscle) return 1e9f;
    const Vec3 axis = prim.b - prim.a;
    const float lengthSquared = fuhgl::math::dot(axis, axis);
    if (lengthSquared < 1e-12f) return 1e9f;
    const Vec3 delta = p - prim.a;
    const float t = fuhgl::math::dot(delta, axis) / lengthSquared;
    const Vec3 transverse = (delta - axis * t) / std::fmax(prim.ra, 1e-5f);
    // Slow longitudinal variation keeps short, torn fibre bundles rather
    // than isotropic bumps. A positive offset retains narrow projections.
    const float fibre = noise.simplex3(transverse.x * 3.5f + 0.7f * t,
                                        transverse.y * 3.5f + 2.1f,
                                        transverse.z * 3.5f - 0.7f * t);
    const float reach = prim.ra * 0.40f * decay *
                        fuhgl::math::smoothstep(0.04f, 0.50f, fibre);
    return std::fmax(original, -muscleCut - reach);
}

/// @brief Index of the prim nearest to p (signed distance), -1 for an empty skeleton.
inline int nearestPrim(const Skeleton& skel, const Vec3& p) {
    float best = 1e9f;
    int idx = -1;
    const auto& prims = skel.prims();
    for (int i = 0; i < static_cast<int>(prims.size()); ++i) {
        if (prims[i].carve) continue;
        const float d = primDistance(prims[i], p);
        if (d < best) { best = d; idx = i; }
    }
    return idx;
}

/// @brief Deterministic 32-bit hash -> [0, 1).
inline float hash01(unsigned seed, unsigned k) {
    std::uint32_t z = seed * 0x9E3779B9u + k * 0x85EBCA6Bu + 0x68E31DA4u;
    z = (z ^ (z >> 16)) * 0x21F0AAADu;
    z = (z ^ (z >> 15)) * 0x735A2D97u;
    z ^= z >> 15;
    return static_cast<float>(z) / 4294967296.f;
}

/// @brief Deterministic 3D cell hash -> feature point in [0,1]^3.
inline Vec3 cellHash(int ix, int iy, int iz, unsigned seed) {
    auto mix = [](std::uint32_t z) {
        z = (z ^ (z >> 16)) * 0x21F0AAADu;
        z = (z ^ (z >> 15)) * 0x735A2D97u;
        return (z ^ (z >> 15));
    };
    std::uint32_t h = seed + 0x9E3779B9u * static_cast<std::uint32_t>(ix * 73856093u ^
                                 static_cast<std::uint32_t>(iy) * 19349663u ^
                                 static_cast<std::uint32_t>(iz) * 83492791u);
    return {static_cast<float>(mix(h)) / 4294967296.f,
            static_cast<float>(mix(h + 1u)) / 4294967296.f,
            static_cast<float>(mix(h + 2u)) / 4294967296.f};
}

/// @brief Worley F1 / F2 (distances to the nearest / second-nearest feature point).
inline void worley3F12(const Vec3& p, unsigned seed, float& f1, float& f2) {
    const int ix = static_cast<int>(std::floor(p.x));
    const int iy = static_cast<int>(std::floor(p.y));
    const int iz = static_cast<int>(std::floor(p.z));
    f1 = 8.f;
    f2 = 8.f;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const Vec3 f = cellHash(ix + dx, iy + dy, iz + dz, seed);
                const Vec3 d{static_cast<float>(dx) + f.x - (p.x - ix),
                             static_cast<float>(dy) + f.y - (p.y - iy),
                             static_cast<float>(dz) + f.z - (p.z - iz)};
                const float dd = fuhgl::math::length(d);
                if (dd < f1) { f2 = f1; f1 = dd; }
                else if (dd < f2) f2 = dd;
            }
}

inline float worley3(const Vec3& p, unsigned seed) {
    float f1, f2;
    worley3F12(p, seed, f1, f2);
    return f1;
}

/// @brief Worley ridged (F2 - F1): ~0 at cell borders, larger inside cells.
inline float worleyRidged3(const Vec3& p, unsigned seed) {
    float f1, f2;
    worley3F12(p, seed, f1, f2);
    return f2 - f1;
}

/// @brief HSV color (h in degrees [0, 360), s/v in [0, 1]).
struct Hsv {
    float h = 0.f, s = 0.f, v = 0.f;
};

inline Hsv rgbToHsv(const Vec3& c) {
    const float mx = std::fmax(c.x, std::fmax(c.y, c.z));
    const float mn = std::fmin(c.x, std::fmin(c.y, c.z));
    const float d = mx - mn;
    Hsv out;
    out.v = mx;
    out.s = mx > 1e-6f ? d / mx : 0.f;
    if (d < 1e-6f) return out;
    float h = 0.f;
    if (mx == c.x) h = 60.f * std::fmod((c.y - c.z) / d, 6.f);
    else if (mx == c.y) h = 60.f * ((c.z - c.x) / d + 2.f);
    else h = 60.f * ((c.x - c.y) / d + 4.f);
    if (h < 0.f) h += 360.f;
    out.h = h;
    return out;
}

inline Vec3 hsvToRgb(const Hsv& c) {
    float hh = std::fmod(c.h, 360.f);
    if (hh < 0.f) hh += 360.f;
    hh /= 60.f;
    const float f = hh - std::floor(hh);
    const float p = c.v * (1.f - c.s);
    const float q = c.v * (1.f - c.s * f);
    const float t = c.v * (1.f - c.s * (1.f - f));
    switch (static_cast<int>(std::floor(hh)) % 6) {
        case 0: return {c.v, t, p};
        case 1: return {q, c.v, p};
        case 2: return {p, c.v, t};
        case 3: return {p, q, c.v};
        case 4: return {t, p, c.v};
        default: return {c.v, p, q};
    }
}

/// @brief Hue interpolation along the shortest arc (degrees).
inline float lerpHue(float a, float b, float t) {
    float d = std::fmod(b - a + 540.f, 360.f) - 180.f;
    float h = a + d * t;
    h = std::fmod(h, 360.f);
    return h < 0.f ? h + 360.f : h;
}

/// @brief Zombie wound mask in [0,1] at object-space point p: a low-frequency patch mask
/// (coverage) times cellular pits (worley F1 near feature points). 0 when woundDepth == 0.
inline float woundMask(const Anatomy& an, const Vec3& p, const Noise& nz) {
    if (an.woundDepth <= 0.f) return 0.f;
    const float f = an.woundFreq;
    const float patch = 0.5f + 0.5f * nz.simplex3(p.x * f * 0.3f + 17.3f, p.y * f * 0.3f - 4.1f,
                                                  p.z * f * 0.3f + 8.7f);
    const float c = clamp01(an.woundCoverage);
    const float inPatch = fuhgl::math::smoothstep(1.f - c - 0.06f, 1.f - c + 0.06f, patch);
    if (inPatch <= 0.f) return 0.f;
    const float w = worley3(p * f, an.seed ^ 0xA5A5F00Du);
    return inPatch * (1.f - fuhgl::math::smoothstep(0.22f, 0.52f, w));
}

/// @brief Cylinder used for uvs and texture baking: through the torso center (node 0), along
/// +Z for horizontal bodies or +Y for upright ones (torso ellipsoid taller than long).
struct BodyFrame {
    Vec3 c{0.f, 0.f, 0.f};
    bool upright = false;
};

inline BodyFrame bodyFrameOf(const Skeleton& s) {
    BodyFrame f;
    if (s.nodes.empty()) return f;
    f.c = s.worldPos(0);
    f.upright = s.nodes[0].ellipsoid.y > s.nodes[0].ellipsoid.z;
    return f;
}

/// @brief (u, v) of point p: u = angle around the axis (seamless), v along the axis over the
/// bounds [bmin, bmax].
inline void cylUv(const BodyFrame& f, const Vec3& bmin, const Vec3& bmax, const Vec3& p,
                  float& u, float& v) {
    if (f.upright) {
        u = std::atan2(p.z - f.c.z, p.x - f.c.x) / kTwoPi + 0.5f;
        v = (p.y - bmin.y) / std::fmax(1e-6f, bmax.y - bmin.y);
    } else {
        u = std::atan2(p.y - f.c.y, p.x - f.c.x) / kTwoPi + 0.5f;
        v = (p.z - bmin.z) / std::fmax(1e-6f, bmax.z - bmin.z);
    }
}

/// @brief Ray (origin on the axis, outward direction) of texel (u, v) — inverse of cylUv.
inline void cylRay(const BodyFrame& f, const Vec3& bmin, const Vec3& bmax, float u, float v,
                   Vec3& o, Vec3& dir) {
    const float a = (u - 0.5f) * kTwoPi;
    if (f.upright) {
        o = {f.c.x, bmin.y + v * (bmax.y - bmin.y), f.c.z};
        dir = {std::cos(a), 0.f, std::sin(a)};
    } else {
        o = {f.c.x, f.c.y, bmin.z + v * (bmax.z - bmin.z)};
        dir = {std::cos(a), std::sin(a), 0.f};
    }
}

/// @brief Point on the surface of an axis-aligned ellipsoid with the given radii in
/// direction `dir` (from its center).
inline Vec3 onEllipsoid(const Vec3& dir, const Vec3& radii) {
    const Vec3 d = fuhgl::math::normalize(dir);
    const float k = std::sqrt((d.x / radii.x) * (d.x / radii.x) + (d.y / radii.y) * (d.y / radii.y) +
                              (d.z / radii.z) * (d.z / radii.z));
    return d / std::fmax(1e-6f, k);
}

/// @brief Rotates the offsets of all descendants of `root` by q (rigid rotation of the
/// subtree around the root joint). Parents must precede children (Skeleton invariant).
inline void rotateSubtree(Skeleton& s, int root, const fuhgl::math::Quat& q) {
    const int n = static_cast<int>(s.nodes.size());
    std::vector<char> in(static_cast<std::size_t>(n), 0);
    in[static_cast<std::size_t>(root)] = 1;
    for (int i = root + 1; i < n; ++i) {
        const int par = s.nodes[i].parent;
        if (par >= 0 && in[static_cast<std::size_t>(par)]) {
            in[static_cast<std::size_t>(i)] = 1;
            s.nodes[i].offset = q * s.nodes[i].offset;
        }
    }
}

/// @brief Automatic wound budget grows from zero to four; explicit counts are
/// retained for art direction and for stable morph-target topology.
inline int zombieWoundCount(const ZombieParams& zp) {
    return zp.bigWounds >= 0 ? zp.bigWounds :
        static_cast<int>(std::round(4.f * clamp01(zp.decay)));
}

/// @brief Same seeded injury side for the skeleton and locomotion.
inline bool zombieLimpLeft(unsigned seed) { return hash01(seed, 1u) < 0.5f; }

/// @brief Shared reach pose for remeshing and character animation. Bring the A-pose
/// arms inward before pitching them forward; rotate whole subtrees to retain bone
/// lengths and attached tissue. A zero raise leaves the caller's rest pose unchanged.
inline void raiseZombieArms(Skeleton& s, const ZombieParams& zp) {
    const float raise = clamp01(zp.armRaise);
    if (raise <= 0.f) return;
    const float decay = clamp01(zp.decay);
    const int count = static_cast<int>(s.nodes.size());
    for (int i = 0; i < count; ++i) {
        const SkeletonNode& shoulder = s.nodes[i];
        if (shoulder.part != BodyPart::ArmUpper || shoulder.layer != TissueLayer::Body) continue;
        if (shoulder.parent >= 0 && s.nodes[shoulder.parent].part == BodyPart::ArmUpper) continue;
        const bool left = !shoulder.name.empty() && shoulder.name.back() == 'L';
        const float side = left ? -1.f : 1.f;
        for (int j = i + 1; j < count; ++j) {
            const SkeletonNode& elbow = s.nodes[j];
            if (elbow.parent != i || elbow.part != BodyPart::ArmLower || elbow.layer != TissueLayer::Body) continue;
            const float spread = std::atan2(side * elbow.offset.x, -elbow.offset.y);
            // At full reach both arms are near parallel, rather than spread in an A-pose.
            rotateSubtree(s, i, fuhgl::math::fromAxisAngle(
                side * (0.12f - spread) * raise, {0.f, 0.f, 1.f}));
            break;
        }
        const bool high = left == (hash01(zp.seed, 2u) < 0.5f);
        const float pitch = (high ? 1.45f : 1.1f) * raise * (0.6f + 0.4f * decay);
        rotateSubtree(s, i, fuhgl::math::fromAxisAngle(-pitch, {1.f, 0.f, 0.f}));
    }
}

/// @brief Colors large open zombie wounds: depth below the *healed* surface (the same body
/// without the wound carves) drives fresh red -> dark flesh, a yellowish fat rim at the edge and
/// a bruise ring on the intact skin around it.
struct WoundShader {
    Skeleton healed;
    Anatomy an;
    std::vector<int> woundPrims;
    const Skeleton* skel = nullptr;
    Noise noise{1u};
    std::vector<int> tissuePrims;

    void init(const Skeleton& s, const Anatomy& a) {
        skel = &s;
        an = a;
        noise = Noise(a.seed);
        woundPrims.clear();
        tissuePrims.clear();
        for (int i = 0; i < static_cast<int>(s.prims().size()); ++i) {
            const auto& pr = s.prims()[i];
            if (pr.wound || (a.tissueSkinK > 0.f && anatomicalMouthCut(s, pr))) woundPrims.push_back(i);
            if (a.tissueSkinK > 0.f && !pr.carve &&
                (anatomicalBone(pr) || pr.layer == TissueLayer::Muscle || pr.layer == TissueLayer::Fat))
                tissuePrims.push_back(i);
        }
        if (woundPrims.empty()) return;
        healed = s;
        for (SkeletonNode& nd : healed.nodes)
            if (nd.wound || (a.tissueSkinK > 0.f && nd.lateCarve && nd.name == "mouthSlit")) { nd.noGeometry = true; }
        healed.finalize();
    }
    bool any() const { return !woundPrims.empty(); }

    float distance(const Vec3& p, float& radius) const {
        float nearest = 1e9f;
        for (int i : woundPrims) {
            const auto& pr = skel->prims()[i];
            // Avoid evaluating noise for vertices far from the wound.
            const float base = ellipsoidSdf(p, pr.a, pr.ra, pr.ell);
            const float wd = an.tissueSkinK > 0.f && an.woundDepth > 0.f && base < pr.ra
                ? anatomicalWoundCuts(pr, p, noise, 0.f).skin : base;
            if (wd < nearest) { nearest = wd; radius = pr.ra; }
        }
        return nearest;
    }

    /// @brief Skin flaps are part of the cut surface, not deeper tissues.
    /// 'intact' is the healed field (including its fine surface detail).
    bool flapAt(const Vec3& p, float intact) const {
        if (tissuePrims.empty() || an.woundDepth <= 0.f) return false;
        const float decay = clamp01(an.woundDepth / (0.22f * std::fmax(0.02f, skel->nodes[0].radius)));
        float skin = 1e9f, flap = 1e9f, radius = 0.f;
        for (int i : woundPrims) {
            const auto& pr = skel->prims()[i];
            if (ellipsoidSdf(p, pr.a, pr.ra, pr.ell) > pr.ra) continue;
            const auto cuts = anatomicalWoundCuts(pr, p, noise, decay);
            if (cuts.skin < skin) { skin = cuts.skin; radius = pr.ra; }
            flap = std::fmin(flap, cuts.flap);
        }
        return radius > 0.f && skin < -0.015f * radius &&
               woundFlapDistance(intact, skin, flap) < 0.035f * radius;
    }

    /// @brief Find the real tissue closest to a cut surface (never on undamaged skin).
    const Skeleton::Prim* exposedTissue(const Vec3& p, float radius) const {
        const Skeleton::Prim* nearest = nullptr;
        float best = 0.12f * radius;
        // Match the CSG surface, including cut faces inside the original
        // muscle/fat volume, rather than only uncut primitive surfaces.
        const float decay = clamp01(an.woundDepth / (0.22f * std::fmax(0.02f, skel->nodes[0].radius)));
        float fatCut = 1e9f, muscleCut = 1e9f, tendonCut = 1e9f;
        for (int i : woundPrims) {
            const auto& wound = skel->prims()[i];
            if (ellipsoidSdf(p, wound.a, wound.ra, wound.ell) > wound.ra) continue;
            const float base = ellipsoidSdf(p, wound.a, wound.ra, wound.ell);
            const auto cuts = decay <= 0.f && anatomicalMouthCut(*skel, wound)
                ? WoundCuts{base, base, base, base, base}
                : anatomicalWoundCuts(wound, p, noise, decay);
            fatCut = std::fmin(fatCut, cuts.fat);
            muscleCut = std::fmin(muscleCut, cuts.muscle);
            tendonCut = std::fmin(tendonCut, cuts.tendon);
        }
        for (int i : tissuePrims) {
            const auto& pr = skel->prims()[i];
            const float original = tissueDistance(pr, p);
            float retained = original;
            if (pr.layer == TissueLayer::Fat) retained = std::fmax(original, -fatCut);
            if (pr.layer == TissueLayer::Muscle)
                retained = std::fmin(std::fmin(std::fmax(original, -muscleCut),
                                     std::fmax(muscleTendonDistance(pr, p, original), -tendonCut)),
                                     frayedMuscleDistance(pr, p, original, muscleCut, decay, noise));
            const float d = std::fabs(retained);
            if (d < best) { best = d; nearest = &pr; }
        }
        return nearest;
    }

    /// @brief Node of the exposed bone at p (ribs/teeth lie INSIDE the body ellipsoids, so the
    /// nearest-prim lookup would color them as flesh), -1 if none.
    int boneAt(const Vec3& p) const {
        if (!skel) return -1;
        if (!tissuePrims.empty()) {
            float radius = 1.f;
            if (distance(p, radius) > 0.04f * radius) return -1;
            const float intact = anatomySdf(healed, an, p);
            if (intact > -0.07f * radius || flapAt(p, intact)) return -1;
            const auto* tissue = exposedTissue(p, radius);
            return tissue && anatomicalBone(*tissue) ? tissue->node : -1;
        }
        int best = -1;
        float bd = 1e9f, br = 1.f;
        for (const Skeleton::Prim& pr : skel->prims()) {
            if (pr.part != BodyPart::Bone) continue;
            const float d = pr.capsule ? capsuleSdf(p, pr.a, pr.b, pr.ra, pr.rb) : ellipsoidSdf(p, pr.a, pr.ra, pr.ell);
            if (d < bd) { bd = d; best = pr.node; br = pr.ra; }
        }
        return (best >= 0 && bd < 0.3f * br) ? best : -1;
    }

    /// @brief Returns false when p is not near a wound; else blends `col` toward the wound
    /// colors (fine = small-scale noise in [-1, 1] for mottling).
    bool shade(const Vec3& p, float fine, Vec3& col, float* exposedWeight = nullptr) const {
        if (exposedWeight) *exposedWeight = 0.f;
        if (woundPrims.empty()) return false;
        float ra = 1.f;
        const float best = distance(p, ra);
        if (best > 0.6f * ra) return false;
        const float intact = anatomySdf(healed, an, p);
        const float depth = std::fmax(0.f, -intact);
        if (an.woundDepth <= 0.f && !tissuePrims.empty()) {
            // A posed living mouth is an oral cavity, not decayed tissue.
            const float inside = fuhgl::math::smoothstep(0.f, 0.12f * ra, depth) *
                                 (1.f - fuhgl::math::smoothstep(0.f, 0.10f * ra, best));
            col = fuhgl::math::lerp(col, Vec3{0.12f, 0.038f, 0.047f}, inside);
            return inside > 0.f;
        }
        if (flapAt(p, intact)) {
            // The outside of a curled sheet retains skin colour, while
            // the deep side reveals a darker, damaged edge.
            const float fold = fuhgl::math::smoothstep(0.035f * ra, 0.16f * ra, depth);
            col = fuhgl::math::lerp(col, Vec3{0.29f, 0.10f, 0.075f} * (0.9f + 0.2f * fine),
                                    0.35f + 0.45f * fold);
            if (exposedWeight) *exposedWeight = 0.6f;
            return true;
        }
        // bruised, blood-smeared skin around the crater
        const bool anatomical = !tissuePrims.empty();
        const float ring = 1.f - fuhgl::math::smoothstep(0.f, (anatomical ? 0.35f : 0.6f) * ra, std::fmax(0.f, best));
        col = fuhgl::math::lerp(col, Vec3{0.30f, 0.10f, 0.12f}, 0.55f * ring);
        // fat/fascia rim, then flesh getting darker with depth
        const float rim = fuhgl::math::smoothstep(0.015f * ra, 0.05f * ra, depth) *
                          (1.f - fuhgl::math::smoothstep(0.08f * ra, 0.16f * ra, depth));
        const float inner = fuhgl::math::smoothstep(0.06f * ra, 0.14f * ra, depth);
        if (exposedWeight && anatomical)
            *exposedWeight = inner * (1.f - fuhgl::math::smoothstep(0.f, 0.08f * ra, best));
        const Vec3 flesh = fuhgl::math::lerp(Vec3{0.55f, 0.08f, 0.07f}, Vec3{0.14f, 0.02f, 0.02f},
                                             fuhgl::math::smoothstep(0.15f * ra, 0.7f * ra, depth)) *
                           (0.85f + 0.3f * fine);
        col = fuhgl::math::lerp(col, Vec3{0.66f, 0.55f, 0.32f} * (0.9f + 0.2f * fine), 0.8f * rim);
        col = fuhgl::math::lerp(col, flesh, inner);
        if (anatomical) {
            // A narrow, discontinuous torn skin lip follows the exact cutter.
            // Depth gates it so it never paints the exposed deeper tissues.
            const float edge = (1.f - fuhgl::math::smoothstep(0.025f * ra, 0.12f * ra, std::fabs(best))) *
                               (1.f - fuhgl::math::smoothstep(0.025f * ra, 0.12f * ra, depth));
            col = fuhgl::math::lerp(col, Vec3{0.23f, 0.075f, 0.055f} * (0.9f + 0.2f * fine), 0.7f * edge);
        }
        if (!tissuePrims.empty() && best < 0.f && depth > 0.07f * ra) {
            const auto* tissue = exposedTissue(p, ra);
            if (tissue && tissue->layer == TissueLayer::Fat)
                col = fuhgl::math::lerp(col, Vec3{0.56f, 0.43f, 0.25f} * (0.9f + 0.2f * fine), 0.8f * inner);
            if (tissue && tissue->layer == TissueLayer::Muscle) {
                // Fibres follow the actual muscle axis rather than a world-space stripe.
                const Vec3 axis = tissue->capsule ? fuhgl::math::normalize(tissue->b - tissue->a) : Vec3{0.f, 1.f, 0.f};
                const Vec3 delta = p - tissue->a;
                const Vec3 transverse = delta - axis * fuhgl::math::dot(delta, axis);
                const float f = 30.f / std::fmax(tissue->ra, 1e-5f);
                const float fibre = noise.simplex3(transverse.x * f, transverse.y * f, transverse.z * f);
                Vec3 muscleColor = Vec3{0.38f, 0.065f, 0.055f} * (0.8f + 0.25f * fibre);
                const float tendon = muscleTendonWeight(*tissue, p);
                muscleColor = fuhgl::math::lerp(muscleColor, Vec3{0.59f, 0.47f, 0.35f} *
                                                      (0.85f + 0.2f * fibre), tendon);
                col = fuhgl::math::lerp(col, muscleColor, 0.8f * inner);
            }
        }
        return true;
    }
};

/// @brief Exposed bone / teeth color with blood staining.
inline Vec3 boneColor(const Skeleton& s, int node, const Vec3& p, float fine, bool decayed = true) {
    const auto& bone = s.nodes[static_cast<std::size_t>(node)];
    const bool realBone = bone.layer == TissueLayer::Skeletal || bone.layer == TissueLayer::DeepBone;
    // Anatomical bone is covered in residual tissue, not polished white.
    Vec3 c = realBone ? Vec3{0.63f, 0.55f, 0.40f} : Vec3{0.86f, 0.81f, 0.66f};
    const std::string& nm = bone.name;
    const bool individualTooth = nm.rfind("teethUpper", 0) == 0 || nm.rfind("teethLower", 0) == 0;
    if (individualTooth) {
        c = decayed ? Vec3{0.68f, 0.59f, 0.39f} : Vec3{0.88f, 0.85f, 0.73f};
        if (!decayed) return c * (0.95f + 0.06f * fine);
    } else if (nm.rfind("teeth", 0) == 0) { // legacy tooth gaps
        const float g = std::fabs(std::sin((p.x * 3.f + p.z) * 260.f));
        c = c * (0.55f + 0.45f * fuhgl::math::smoothstep(0.1f, 0.35f, g));
    }
    const float blood = realBone ? fuhgl::math::smoothstep(-0.15f, 0.45f, fine)
                                 : fuhgl::math::smoothstep(0.25f, 0.6f, fine);
    return fuhgl::math::lerp(c * (0.92f + 0.1f * fine), Vec3{0.40f, 0.07f, 0.05f},
                            (realBone ? 0.65f : 0.45f) * blood);
}

} // namespace fuhglgraphics::procedural::detail
