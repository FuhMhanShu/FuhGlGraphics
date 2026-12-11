// G32 procedural creature pipeline (design: docs/world/creatures.md): allometric
// blueprint -> bilateral skeleton graph -> 3-layer anatomy SDF (bone/muscle/skin + fat +
// belly sag, simplex + worley detail in the field) -> marching-cubes surface with curvature
// and material masks -> Gray-Scott Turing pattern + countershading bake (UV-free, object
// space) -> analytic two-bone IK gait with spine traveling wave and breathing -> optional
// zombie mode (posture, wounds, decay colors, shuffling gait).
// Pure CPU, deterministic per seed, no GL.

#include <fuhglgraphics/procedural/creaturegen.hpp>
#include <fuhglgraphics/procedural/creature_rig.hpp>

#include <fuhglgraphics/procedural/marching_cubes.hpp>
#include <fuhglgraphics/procedural/noise.hpp>
#include <fuhglgraphics/procedural/sdf.hpp>

#include "creature_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace fuhglgraphics::procedural {

using fuhgl::math::Vec3;
using namespace detail;

namespace {

/// @brief Keratin parts stay sharp (near-hard min).
bool isKeratinPart(BodyPart p) {
    return p == BodyPart::Horn || p == BodyPart::Foot || p == BodyPart::Jaw;
}

/// @brief Material mask: horns and hooves/claws are keratin; the jaw only blends sharply
/// (teeth line) but keeps the skin material, otherwise the whole muzzle turned bone-white.
SurfaceMaterial materialOf(BodyPart p) {
    if (p == BodyPart::Horn || p == BodyPart::Foot || p == BodyPart::Bone) return SurfaceMaterial::Keratin;
    if (p == BodyPart::Eye) return SurfaceMaterial::Eye;
    if (p == BodyPart::Hair) return SurfaceMaterial::Hair;
    return SurfaceMaterial::Skin;
}

/// @brief Muscle strand capsule with a fusiform (spindle) radius profile along the segment:
/// thin at the tendons, thick at the muscle belly.
float muscleCapsuleSdf(const Vec3& p, const Vec3& a, const Vec3& b, float ra, float rb) {
    const Vec3 ab = b - a;
    const float l2 = fuhgl::math::dot(ab, ab);
    const float t = l2 > 1e-9f ? fuhgl::math::clamp(fuhgl::math::dot(p - a, ab) / l2, 0.f, 1.f) : 0.f;
    const float bell = 0.55f + 0.45f * std::pow(std::fmax(0.f, std::sin(fuhgl::math::kPi * t)), 0.7f);
    const float r = (ra + (rb - ra) * t) * bell;
    return fuhgl::math::length((p - a) - ab * t) - r;
}

/// @brief Analytic SDF gradient (central differences).
Vec3 sdfGradient(const std::function<float(const Vec3&)>& f, const Vec3& p, float h) {
    return {(f({p.x + h, p.y, p.z}) - f({p.x - h, p.y, p.z})) / (2.f * h),
            (f({p.x, p.y + h, p.z}) - f({p.x, p.y - h, p.z})) / (2.f * h),
            (f({p.x, p.y, p.z + h}) - f({p.x, p.y, p.z - h})) / (2.f * h)};
}

/// @brief SDF Laplacian (central differences) — ~2x mean curvature at the surface.
float sdfLaplacian(const std::function<float(const Vec3&)>& f, const Vec3& p, float h) {
    const float c = f(p);
    float sum = -6.f * c;
    sum += f({p.x + h, p.y, p.z}) + f({p.x - h, p.y, p.z});
    sum += f({p.x, p.y + h, p.z}) + f({p.x, p.y - h, p.z});
    sum += f({p.x, p.y, p.z + h}) + f({p.x, p.y, p.z - h});
    return sum / (h * h);
}

/// @brief Lowest point of all node ellipsoids (world y), from the unfinalized offsets.
float lowestEllipsoidBottom(const Skeleton& s) {
    std::vector<float> wy(s.nodes.size(), 0.f);
    float lo = 1e9f;
    for (std::size_t i = 0; i < s.nodes.size(); ++i) {
        const SkeletonNode& nd = s.nodes[i];
        wy[i] = (nd.parent >= 0 ? wy[static_cast<std::size_t>(nd.parent)] : 0.f) + nd.offset.y;
        lo = std::fmin(lo, wy[i] - nd.radius * nd.ellipsoid.y);
    }
    return lo;
}

} // namespace

// --- 1. evolutionary blueprint & allometry -----------------------------------------

Blueprint deriveBlueprint(const Ecology& eco, unsigned seed) {
    Blueprint bp;
    bp.seed = seed;
    const float m = fuhgl::math::clamp(eco.bodyMassKg, 0.05f, 5000.f);
    bp.bodyMassKg = m;
    const float lm = std::log(m); // log-domain keeps the power laws numerically stable
    // size-driven allometric power laws (sub-isometric: real animals grow slimmer)
    // (coefficients calibrated on real animals: 1 kg ~ rabbit, 80 kg ~ deer, 5 t ~ elephant;
    // the former 0.19 m body radius at 1 kg made every animal a ball 3x too fat)
    bp.bodyLength = 0.42f * std::exp(0.27f * lm);  // body length ~ M^0.27
    bp.bodyRadius = 0.068f * std::exp(0.29f * lm); // body radius ~ M^0.29
    bp.boneRadius = 0.011f * std::exp(0.36f * lm); // Galileo: bone radius ~ M^0.36
    bp.legLength  = 0.30f * std::exp(0.25f * lm);  // leg length ~ M^0.25
    bp.neckLength = 0.20f * bp.bodyLength;
    bp.headSize   = 0.55f * bp.bodyRadius;
    bp.tailLength = 0.60f * bp.bodyLength;
    // diet -> eye position: predators frontal (binocular overlap), prey lateral (panoramic)
    switch (eco.diet) {
        case Diet::Carnivore: bp.eyeForward = 0.85f; break;
        case Diet::Herbivore: bp.eyeForward = 0.10f; break;
        case Diet::Omnivore:  bp.eyeForward = 0.45f; break;
    }
    // eye size ~ headSize * M^0.05 (relative to a 20 kg reference animal)
    bp.eyeSize = 0.17f * bp.headSize * std::exp(0.05f * (lm - std::log(20.f)));
    // climate -> Bergmann/Allen: compact body + fat + fur in the cold, large ears in heat
    float earScale = 1.f, fatMul = 1.f, fur = 0.5f, compact = 1.f;
    switch (eco.climate) {
        case Climate::Polar:     earScale = 0.4f; fatMul = 2.5f; fur = 1.0f;  compact = 1.15f; break;
        case Climate::Temperate: earScale = 1.0f; fatMul = 1.0f; fur = 0.5f;  compact = 1.00f; break;
        case Climate::Tropical:  earScale = 1.6f; fatMul = 0.4f; fur = 0.15f; compact = 0.90f; break;
        case Climate::Arid:      earScale = 1.8f; fatMul = 0.3f; fur = 0.25f; compact = 0.92f; break;
    }
    bp.bodyRadius *= compact;
    bp.fatThickness = 0.03f * bp.bodyRadius * fatMul;
    bp.furDensity = fur;
    bp.earSize = 0.32f * bp.headSize * earScale;
    // horns on large non-carnivores
    bp.horns = eco.diet != Diet::Carnivore && m > 30.f;
    bp.hornLength = 0.9f * bp.headSize;
    // locomotion -> leg pairs, torso orientation, tail length
    switch (eco.locomotion) {
        case Locomotion::Quadruped:  bp.legPairs = 2; bp.upright = false; break;
        case Locomotion::Biped:      bp.legPairs = 1; bp.upright = true;
                                     bp.legLength *= 1.25f; // bipeds carry the body on one pair
                                     bp.tailLength = 0.15f * bp.bodyLength; break;
        case Locomotion::Serpentine: bp.legPairs = 0; bp.upright = false;
                                     bp.bodyRadius *= 0.7f;
                                     bp.headSize = 0.75f * bp.bodyRadius;
                                     bp.neckLength = 0.08f * bp.bodyLength;
                                     bp.horns = false;
                                     bp.earSize *= 0.15f;
                                     bp.tailLength = 1.6f * bp.bodyLength; break;
    }
    // coupling constraint: the tail never exceeds the length budget of the body plan
    bp.tailLength = std::fmin(bp.tailLength, 2.f * bp.bodyLength);
    return bp;
}

Skeleton buildBlueprintSkeleton(const Blueprint& bp) {
    Skeleton s;
    const Noise nz(bp.seed);
    // controlled micro-asymmetry: a few percent of the local segment length, seeded
    const auto jitter = [&](Vec3& off, float segLen, int nodeIdx) {
        const float amp = 0.02f * segLen;
        off.x += nz.simplex3(nodeIdx * 1.7f, off.y * 3.f, off.z * 3.f) * amp;
        off.y += nz.simplex3(nodeIdx * 2.3f + 9.f, off.x * 3.f, off.z * 3.f) * amp * 0.5f;
    };
    const float R = bp.bodyRadius;
    const float hs = bp.headSize;
    const bool serpent = bp.legPairs == 0;
    const float ellZ = std::fmax(1.f, bp.bodyLength / (2.f * R));
    // upright bodies carry their length vertically (the old z stretch of 0.6 ellZ made long
    // bipeds horizontal again)
    const Vec3 torsoEll = bp.upright ? Vec3{0.95f, std::fmax(1.5f, 0.75f * ellZ), 1.1f}
                                     : Vec3{1.f, 0.85f, ellZ};
    // root height is fitted at the end (feet / belly exactly on y = 0)
    const int torso = s.addNode("torso", -1, {0.f, 0.f, 0.f}, R, torsoEll, BodyPart::Torso);
    const float torsoTop = R * torsoEll.y;
    const float torsoFront = R * torsoEll.z;
    // neck + head: horizontal bodies reach forward, upright bodies carry the head on top
    const Vec3 neckOff = bp.upright ? Vec3{0.f, 0.85f * torsoTop, 0.35f * torsoFront}
                                    : Vec3{0.f, 0.25f * R, 0.85f * torsoFront};
    const Vec3 headOff = bp.upright ? Vec3{0.f, 0.7f * bp.neckLength + 0.4f * hs, 0.5f * bp.neckLength}
                       : serpent    ? Vec3{0.f, 0.1f * R, bp.neckLength + 0.6f * hs}
                                    : Vec3{0.f, 0.18f * R + 0.3f * bp.neckLength, bp.neckLength};
    const int neck = s.addNode("neck", torso, neckOff, (serpent ? 0.8f : 0.45f) * R,
                               {1.f, 1.f, 1.3f}, BodyPart::Neck);
    const Vec3 headEll = serpent ? Vec3{0.9f, 0.6f, 1.3f} : Vec3{0.9f, 0.8f, 1.2f};
    const Vec3 headR = headEll * hs;
    const int head = s.addNode("head", neck, headOff, hs, headEll, BodyPart::Head);
    s.addNode("jaw", head, {0.f, -0.35f * hs, 0.7f * hs}, 0.55f * hs, {0.9f, 0.5f, 1.f},
              BodyPart::Jaw);
    // eyes on the head surface (they used to sit completely inside the skull): prey lateral,
    // predator frontal; the eyeball protrudes ~60 % of its radius
    const Vec3 eyeDir = fuhgl::math::normalize(
        fuhgl::math::lerp(Vec3{1.f, 0.45f, 0.35f}, Vec3{0.38f, 0.40f, 1.f}, bp.eyeForward));
    const Vec3 eyeSurf = onEllipsoid(eyeDir, headR);
    const Vec3 eyePos = eyeSurf - eyeDir * (0.4f * bp.eyeSize);
    s.addNode("eyeL", head, {-eyePos.x, eyePos.y, eyePos.z}, bp.eyeSize, {1.f, 1.f, 1.f}, BodyPart::Eye);
    s.addNode("eyeR", head, { eyePos.x, eyePos.y, eyePos.z}, bp.eyeSize, {1.f, 1.f, 1.f}, BodyPart::Eye);
    if (bp.horns) {
        // horn = base on the skull + tip (tapered keratin capsule), curving out and back
        const float hr = 0.16f * hs;
        const Vec3 base = onEllipsoid({0.45f, 0.85f, -0.15f}, headR) * 0.92f;
        const Vec3 tip = fuhgl::math::normalize(Vec3{0.45f, 0.8f, -0.4f}) * bp.hornLength;
        const int hl = s.addNode("hornL", head, {-base.x, base.y, base.z}, hr, {1.f, 1.f, 1.f},
                                 BodyPart::Horn, 0.3f);
        const int hrn = s.addNode("hornR", head, {base.x, base.y, base.z}, hr, {1.f, 1.f, 1.f},
                                  BodyPart::Horn, 0.3f);
        s.addNode("hornTipL", hl, {-tip.x, tip.y, tip.z}, 0.3f * hr, {1.f, 1.f, 1.f}, BodyPart::Horn, 0.3f);
        s.addNode("hornTipR", hrn, {tip.x, tip.y, tip.z}, 0.3f * hr, {1.f, 1.f, 1.f}, BodyPart::Horn, 0.3f);
    }
    // ears: flat upright ellipsoids standing on the skull (Allen's rule drives earSize)
    const float er = 0.5f * bp.earSize;
    const Vec3 earBase = onEllipsoid({0.55f, 0.8f, -0.35f}, headR) + Vec3{0.f, 0.7f * er, 0.f};
    s.addNode("earL", head, {-earBase.x, earBase.y, earBase.z}, er, {0.45f, 1.3f, 0.75f}, BodyPart::Head);
    s.addNode("earR", head, { earBase.x, earBase.y, earBase.z}, er, {0.45f, 1.3f, 0.75f}, BodyPart::Head);
    // legs: quadrupeds get a front (shoulder) and a hind (hip) pair, bipeds only the hind
    // pair under the upright torso; the right side is the mirror of the left
    for (int pair = 0; pair < bp.legPairs; ++pair) {
        const bool front = bp.legPairs == 2 && pair == 0;
        const float z = bp.upright ? 0.f : (front ? 0.35f : -0.35f) * bp.bodyLength;
        const float y = bp.upright ? -0.8f * torsoTop : -0.15f * R;
        const float xs = bp.upright ? 0.5f : 0.45f;
        for (int side = 0; side < 2; ++side) {
            const std::string suf = side == 0 ? "L" : "R";
            Vec3 o1{(side == 0 ? -xs : xs) * R, y, z};
            Vec3 o2{0.f, -0.55f * bp.legLength, 0.06f * bp.legLength};  // knee/elbow slightly forward
            Vec3 o3{0.f, -0.45f * bp.legLength, -0.02f * bp.legLength};
            const int base = static_cast<int>(s.nodes.size());
            jitter(o1, R, base);
            jitter(o2, bp.legLength, base + 1);
            jitter(o3, bp.legLength, base + 2);
            const int upper = s.addNode(std::string(front ? "shoulder" : "hip") + suf, torso,
                                        o1, 1.8f * bp.boneRadius, {1.f, 1.f, 1.f},
                                        BodyPart::LegUpper);
            const int lower = s.addNode(std::string(front ? "elbow" : "knee") + suf, upper,
                                        o2, 1.3f * bp.boneRadius, {1.f, 1.f, 1.f},
                                        BodyPart::LegLower);
            s.addNode(std::string(front ? "footF" : "footH") + suf, lower,
                      o3, bp.boneRadius, {0.9f, 0.4f, 1.4f}, BodyPart::Foot);
        }
    }
    // tail chain, tapering; serpentine tails lie on the ground, upright tails start low
    const int tailSegs = fuhgl::math::clamp(static_cast<int>(bp.tailLength / (0.25f * R)), 3, 8);
    int prev = torso;
    float prevY = 0.f; // torso-relative world y of the previous tail node
    const float torsoCenterY = R * torsoEll.y; // serpentine: belly on the ground
    for (int i = 0; i < tailSegs; ++i) {
        const float t = static_cast<float>(i + 1) / tailSegs;
        const float r = serpent ? R * (0.92f - 0.82f * t) : R * (0.55f - 0.5f * t);
        Vec3 off{0.f, 0.02f * R, -bp.tailLength / tailSegs};
        if (serpent) {
            const float y = 0.8f * r - torsoCenterY; // tail underside on the ground
            off.y = y - prevY;
            prevY = y;
        } else if (bp.upright && i == 0) {
            off = {0.f, -0.7f * torsoTop, -0.6f * R};
        }
        jitter(off, bp.tailLength / tailSegs, static_cast<int>(s.nodes.size()));
        prev = s.addNode("tail" + std::to_string(i + 1), prev, off, r, {1.f, 0.8f, 1.f},
                         BodyPart::Tail);
    }
    // ground fit: lift the root so the lowest ellipsoid (feet, or the belly) touches y = 0
    s.nodes[static_cast<std::size_t>(torso)].offset.y = -lowestEllipsoidBottom(s);
    s.finalize();
    return s;
}

Anatomy deriveAnatomy(const Blueprint& bp) {
    Anatomy an;
    const float R = bp.bodyRadius;
    an.seed = bp.seed;
    an.boneBlendK = 0.02f * R;
    an.muscleBlendK = 0.08f * R;
    an.skinBlendK = 0.18f * R;
    an.sagAmp = 0.05f * R;
    an.sagHeight = 2.f * (bp.legLength + R);
    an.detailAmp = 0.018f * R;
    an.detailFreq = 6.f / std::fmax(0.05f, R);
    // keratin scales only on (nearly) furless bodies (reptile-like); fur stays smooth
    an.scaleAmp = 0.015f * R * fuhgl::math::smoothstep(0.35f, 0.1f, bp.furDensity);
    an.scaleFreq = 9.f / std::fmax(0.05f, R);
    an.fatThickness = bp.fatThickness;
    return an;
}

// --- 2. anatomically layered SDF ----------------------------------------------------

namespace {

/// @brief Monotone cubic (Fritsch-Carlson) interpolation of channel `c` of the trunk slices
/// at y (no overshoot between strongly different rows, e.g. crotch -> hips).
float loftChannel(const std::vector<LoftSkin::Slice>& T, int i, float y, float LoftSkin::Slice::*c) {
    const int n = static_cast<int>(T.size());
    const auto slope = [&](int k) { return (T[k + 1].*c - T[k].*c) / std::fmax(1e-6f, T[k + 1].y - T[k].y); };
    const auto tangent = [&](int k) {
        if (k <= 0) return slope(0);
        if (k >= n - 1) return slope(n - 2);
        const float d0 = slope(k - 1), d1 = slope(k);
        if (d0 * d1 <= 0.f) return 0.f;
        const float h0 = T[k].y - T[k - 1].y, h1 = T[k + 1].y - T[k].y;
        const float w1 = 2.f * h1 + h0, w2 = h1 + 2.f * h0;
        return (w1 + w2) / (w1 / d0 + w2 / d1);
    };
    const float h = std::fmax(1e-6f, T[i + 1].y - T[i].y), t = (y - T[i].y) / h;
    const float t2 = t * t, t3 = t2 * t;
    return (2.f * t3 - 3.f * t2 + 1.f) * (T[i].*c) + (t3 - 2.f * t2 + t) * h * tangent(i) +
           (-2.f * t3 + 3.f * t2) * (T[i + 1].*c) + (t3 - t2) * h * tangent(i + 1);
}

/// @brief Rotates v by the shortest arc that turns direction `from` into `to` (or back).
Vec3 rotateArc(const Vec3& v, const Vec3& from, const Vec3& to, bool inverse) {
    const Vec3 a = fuhgl::math::normalize(from), b = fuhgl::math::normalize(to);
    Vec3 ax = fuhgl::math::cross(a, b);
    const float sn = fuhgl::math::length(ax), cs = fuhgl::math::dot(a, b);
    if (sn < 1e-6f) return v;
    ax = ax / sn;
    const float s2 = inverse ? -sn : sn;
    return v * cs + fuhgl::math::cross(ax, v) * s2 + ax * (fuhgl::math::dot(ax, v) * (1.f - cs));
}

/// @brief Lofted skin (LoftSkin): trunk superellipse slices (posed with the spine segments)
/// united with the limb tubes along the posed joints.
float loftSdf(const LoftSkin& L, const Skeleton& skel, const Vec3& p) {
    float d = 1e9f;
    const auto& T = L.trunk;
    if (T.size() >= 2) {
        // posed point -> rest frame: rigid transform per spine segment, blended by height
        Vec3 q = p;
        if (L.spine[0] >= 0) {
            Vec3 Pp[4];
            float moved = 0.f;
            for (int i = 0; i < 4; ++i) {
                Pp[i] = skel.worldPos(L.spine[i]);
                moved += fuhgl::math::length(Pp[i] - L.spineRest[i]);
            }
            if (moved > 1e-5f) {
                Vec3 acc{0.f, 0.f, 0.f};
                float wsum = 0.f;
                for (int sg = 0; sg < 3; ++sg) {
                    const Vec3 m = L.spineRest[sg] + rotateArc(p - Pp[sg], L.spineRest[sg + 1] - L.spineRest[sg],
                                                              Pp[sg + 1] - Pp[sg], true);
                    const float y0 = sg == 0 ? -1e9f : L.spineRest[sg].y, y1 = sg == 2 ? 1e9f : L.spineRest[sg + 1].y;
                    const float band = 0.04f;
                    const float wgt = fuhgl::math::smoothstep(y0 - band, y0 + band, m.y) *
                                      (1.f - fuhgl::math::smoothstep(y1 - band, y1 + band, m.y)) + 1e-6f;
                    acc = acc + m * wgt;
                    wsum += wgt;
                }
                q = acc / wsum;
            }
        }
        const int n = static_cast<int>(T.size());
        const float y = fuhgl::math::clamp(q.y, T[0].y, T[static_cast<std::size_t>(n - 1)].y);
        int i = 0;
        while (i < n - 2 && y > T[static_cast<std::size_t>(i + 1)].y) ++i;
        const float a = std::fmax(1e-4f, loftChannel(T, i, y, &LoftSkin::Slice::halfWidth));
        const float b = std::fmax(1e-4f, loftChannel(T, i, y, &LoftSkin::Slice::halfDepth));
        const float zc = loftChannel(T, i, y, &LoftSkin::Slice::zMid);
        const float x = std::fabs(q.x), z = std::fabs(q.z - zc), e = L.exponent;
        const float f = std::pow(x / a, e) + std::pow(z / b, e);
        const float Fq = std::pow(std::fmax(f, 1e-12f), 1.f / e);
        const float d2 = Fq >= 1.f ? std::sqrt(x * x + z * z) * (1.f - 1.f / Fq) : (Fq - 1.f) * std::fmin(a, b);
        const float dy = std::fmax(T[0].y - q.y, q.y - T[static_cast<std::size_t>(n - 1)].y);
        d = dy > 0.f ? (d2 > 0.f ? std::sqrt(d2 * d2 + dy * dy) : dy) : d2;
    }
    for (const LoftSkin::Tube& t : L.tubes) {
        const Vec3 A = skel.worldPos(t.a), B = skel.worldPos(t.b), ab = B - A;
        const float l2 = fuhgl::math::dot(ab, ab);
        const float tt = l2 > 1e-12f ? fuhgl::math::clamp(fuhgl::math::dot(p - A, ab) / l2, 0.f, 1.f) : 0.f;
        const float u = tt * 8.f;
        const int k = std::min(7, static_cast<int>(u));
        const float fr = u - static_cast<float>(k);
        const auto cr = [&](const float* v) { // Catmull-Rom over the 9 samples
            const float p0 = v[std::max(0, k - 1)], p1 = v[k], p2 = v[k + 1], p3 = v[std::min(8, k + 2)];
            const float f2 = fr * fr, f3 = f2 * fr;
            return 0.5f * (2.f * p1 + (p2 - p0) * fr + (2.f * p0 - 5.f * p1 + 4.f * p2 - p3) * f2 + (3.f * p1 - p0 - 3.f * p2 + p3) * f3);
        };
        const Vec3 axis = A + ab * tt + Vec3{0.f, 0.f, cr(t.dz)};
        d = sminK(d, fuhgl::math::length(p - axis) - cr(t.r), L.blendK);
    }
    return d;
}

/// @brief Unsigned distance from p to the triangle abc.
float triangleDistance(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
    using fuhgl::math::cross;
    using fuhgl::math::dot;
    const Vec3 ba = b - a, cb = c - b, ac = a - c, pa = p - a, pb = p - b, pc = p - c;
    const Vec3 nor = cross(ba, ac);
    const auto sgn = [](float v) { return v >= 0.f ? 1.f : -1.f; };
    const auto seg = [&](const Vec3& e, const Vec3& q) {
        const float t = fuhgl::math::clamp(dot(e, q) / std::fmax(1e-12f, dot(e, e)), 0.f, 1.f);
        const Vec3 d = e * t - q;
        return dot(d, d);
    };
    float d2;
    if (sgn(dot(cross(ba, nor), pa)) + sgn(dot(cross(cb, nor), pb)) + sgn(dot(cross(ac, nor), pc)) < 2.f)
        d2 = std::fmin(std::fmin(seg(ba, pa), seg(cb, pb)), seg(ac, pc));
    else
        d2 = dot(nor, pa) * dot(nor, pa) / std::fmax(1e-12f, dot(nor, nor));
    return std::sqrt(d2);
}

/// @brief Membranes of the skeleton (wing skin): triangle fans over the posed joints.
float membraneSdf(const Skeleton& skel, const Vec3& p) {
    float d = 1e9f;
    for (const Skeleton::Membrane& m : skel.membranes) {
        if (m.ring.size() < 3) continue;
        const Vec3 o = skel.worldPos(m.ring[0]);
        for (std::size_t i = 1; i + 1 < m.ring.size(); ++i)
            d = std::fmin(d, triangleDistance(p, o, skel.worldPos(m.ring[i]), skel.worldPos(m.ring[i + 1])) -
                                 m.halfThickness);
    }
    return d;
}

/// @brief Hot-path layered SDF (bone / muscle / skin+fat+belly sag, detail, zombie wounds).
float anatomySdfImpl(const Skeleton& skel, const Anatomy& an, const Vec3& p, const Noise& nz) {
    const float margin = an.skinBlendK + an.fatThickness + an.sagAmp +
                         2.f * (an.detailAmp + an.scaleAmp) + 0.05f;
    float dBone = 1e9f, dMuscle = 1e9f, dSkin = 1e9f;
    // tissue bodies: the sculpted head (+ hair cap) is its own channel, joined to the neck
    // tissue with a small radius (the full skin radius swelled jaw and skull ~1 cm)
    float dHead = 1e9f;
    const bool tissueBody = an.tissueSkinK > 0.f;
    float dCarve = 1e9f, dEye = 1e9f, dOver = 1e9f, dBoneX = 1e9f, carveK = 0.f, eyeK = 0.f;
    // Separate large wound cutters from facial openings. Each soft tissue layer
    // receives its own cut; the original bone field is not subtracted.
    float wound = 1e9f, muscleCut = 1e9f, fatCut = 1e9f, tendonCut = 1e9f, flapCut = 1e9f;
    float tTendon = 1e9f;
    float overKw = 0.f, overW = 0.f; // distance-weighted overlay blend radius (continuous)
    float cheekHollow = 1e9f;
    float dLate = 1e9f, lateK = 0.f;  // carves after the overlays (eye fissures)
    // tissue bodies (TissueLayer nodes): bones, muscles, fat pads in their own channels
    float tBone = 1e9f, tMuscle = 1e9f, tFat = 1e9f, tSkin = 1e9f, tBoneHull = 1e9f, tBoneCarve = 1e9f;
    // lofted skin (LoftSkin): its transition shapes and the hands / feet of the tissue body
    float tShape = 1e9f, tEnd = 1e9f;
    const LoftSkin* loft = skel.loft.get();
    // limb skin per side: blended into the trunk with a small radius, so hanging arms and
    // the thighs do not web into the torso / each other
    float tLimb[4] = {1e9f, 1e9f, 1e9f, 1e9f}; // armL, armR, legL, legR
    const bool skinView = an.view == AnatomyView::Skin;
    const float tissueK = an.tissueSkinK > 0.f ? an.tissueSkinK : 0.6f * an.skinBlendK;
    for (const Skeleton::Prim& prim : skel.prims()) {
        // the ellipsoid bound scales distances by its shortest axis: outside the box along a
        // long axis the field grows slower, so the cull margin grows by the axis ratio (else
        // the blend is cut off at the box faces -> straight seams in the skin)
        // (tissue prims only: the classic blob creatures keep their tuned look)
        const float pm = prim.capsule || prim.layer == TissueLayer::Body ? margin
                                      : margin * std::fmax(prim.ell.x, std::fmax(prim.ell.y, prim.ell.z)) /
                                            std::fmax(1e-3f, std::fmin(prim.ell.x, std::fmin(prim.ell.y, prim.ell.z)));
        if (p.x < prim.aabbMin.x - pm || p.x > prim.aabbMax.x + pm ||
            p.y < prim.aabbMin.y - pm || p.y > prim.aabbMax.y + pm ||
            p.z < prim.aabbMin.z - pm || p.z > prim.aabbMax.z + pm)
            continue;
        if (prim.layer != TissueLayer::Body) {
            if (prim.carve) { // openings in the bones (orbits, nasal aperture): skeleton views only
                tBoneCarve = std::fmin(tBoneCarve, ellipsoidSdf(p, prim.a, prim.ra, prim.ell));
                continue;
            }
            const float pd = tissueDistance(prim, p);
            switch (prim.layer) {
                // head tissue (skull, jaw muscles) stays inside the sculpted head: it is shown in
                // the anatomy views but never shapes the skin
                case TissueLayer::DeepBone: tBone = sminK(tBone, pd, an.boneBlendK * prim.blend); break;
                case TissueLayer::Skeletal:
                    tBone = sminK(tBone, pd, an.boneBlendK * prim.blend);
                    if (prim.part != BodyPart::Head) tBoneHull = sminK(tBoneHull, pd, an.boneBlendK * prim.blend);
                    if (loft && (prim.part == BodyPart::Hand || prim.part == BodyPart::Foot))
                        tEnd = sminK(tEnd, pd, tissueK * prim.blend);
                    break;
                case TissueLayer::Skin: tShape = sminK(tShape, pd, (loft ? loft->shapeK : tissueK) * prim.blend); break;
                case TissueLayer::Muscle:
                    tMuscle = sminK(tMuscle, pd, an.muscleBlendK * prim.blend * 0.5f);
                    if (skinView && an.woundDepth > 0.f)
                        tTendon = std::fmin(tTendon, muscleTendonDistance(prim, p, pd));
                    if (prim.part == BodyPart::Head) break;
                    if (loft) {
                        if (prim.part == BodyPart::Hand || prim.part == BodyPart::Foot) tEnd = sminK(tEnd, pd, tissueK * prim.blend);
                        break;
                    }
                    {
                        const bool arm = prim.part == BodyPart::ArmUpper || prim.part == BodyPart::ArmLower || prim.part == BodyPart::Hand;
                        const bool leg = prim.part == BodyPart::LegUpper || prim.part == BodyPart::LegLower;
                        const float cx = prim.capsule ? 0.5f * (prim.a.x + prim.b.x) : prim.a.x;
                        if (arm || leg) {
                            float& d = tLimb[(leg ? 2 : 0) + (cx > 0.f ? 1 : 0)];
                            d = sminK(d, pd, tissueK * prim.blend);
                        } else {
                            tSkin = sminK(tSkin, pd, tissueK * prim.blend);
                        }
                    }
                    break;
                case TissueLayer::Fat: tFat = sminK(tFat, pd, tissueK * prim.blend); break;
                default: break;
            }
            continue;
        }
        if (!skinView) continue; // classic blob prims belong to the skin only
        const bool mouthCut = tissueBody && anatomicalMouthCut(skel, prim);
        if (prim.carve && prim.lateCarve && !mouthCut) {
            dLate = std::fmin(dLate, ellipsoidSdf(p, prim.a, prim.ra, prim.ell));
            lateK = std::fmax(lateK, 0.25f * prim.ra * std::fmin(prim.ell.x, std::fmin(prim.ell.y, prim.ell.z)));
            continue;
        }
        if (prim.carve) { // sockets/slits/wounds: subtracted after the union (below)
            float dc = ellipsoidSdf(p, prim.a, prim.ra, prim.ell);
            if (prim.wound || mouthCut) {
                if (tissueBody) {
                    const float decay = clamp01(an.woundDepth / (0.22f * std::fmax(0.02f, skel.nodes[0].radius)));
                    const WoundCuts cuts = mouthCut && decay <= 0.f
                        ? WoundCuts{dc, dc, dc, dc, dc}
                        : anatomicalWoundCuts(prim, p, nz, decay);
                    wound = std::fmin(wound, cuts.skin);
                    fatCut = std::fmin(fatCut, cuts.fat);
                    muscleCut = std::fmin(muscleCut, cuts.muscle);
                    tendonCut = std::fmin(tendonCut, cuts.tendon);
                    flapCut = std::fmin(flapCut, cuts.flap);
                    continue;
                }
                dc = openWoundDistance(prim, p, nz);
            }
            dCarve = std::fmin(dCarve, dc);
            carveK = std::fmax(carveK, 0.35f * prim.ra * std::fmin(prim.ell.x, std::fmin(prim.ell.y, prim.ell.z)));
            continue;
        }
        if (prim.part == BodyPart::Eye && !prim.capsule) { // eyeballs sit IN the carved sockets
            const float de = ellipsoidSdf(p, prim.a, prim.ra, prim.ell);
            if (de < dEye) { dEye = de; eyeK = 0.12f * prim.ra; }
            continue;
        }
        if (prim.part == BodyPart::Bone) { // exposed bone: survives the wound carving
            const float db = prim.capsule ? capsuleSdf(p, prim.a, prim.b, prim.ra, prim.rb)
                                          : ellipsoidSdf(p, prim.a, prim.ra, prim.ell);
            dBoneX = sminK(dBoneX, db, 0.3f * prim.ra);
            continue;
        }
        if (prim.overlay) { // unlinked surface features (lids, lips, cheeks) on top of the carving
            if (tissueBody && an.woundDepth > 0.f && prim.part == BodyPart::Head) {
                const auto& node = skel.nodes[prim.node];
                if (node.name == "cheekL" || node.name == "cheekR") {
                    const float decay = clamp01(an.woundDepth / (0.22f * std::fmax(0.02f, skel.nodes[0].radius)));
                    // The cheek apple is tied to the head; waste the soft pad
                    // below the zygomatic arch, not the underlying cheekbone.
                    const float headRadius = skel.nodes[node.parent].radius;
                    const float side = node.name.back() == 'L' ? -1.f : 1.f;
                    const Vec3 centre = prim.a + Vec3{side * 0.13f, -0.07f, 0.37f} * headRadius;
                    const float radius = headRadius * 0.32f * decay;
                    if (radius > 1e-5f)
                        cheekHollow = std::fmin(cheekHollow, ellipsoidSdf(p, centre, radius, {1.f, 1.3f, 1.15f}));
                }
            }
            // blend radius from the feature's own size: face features are smaller than the
            // body's skin blend radius and would melt into a featureless blob otherwise
            const float rf = prim.ra * std::fmin(prim.ell.x, std::fmin(prim.ell.y, prim.ell.z));
            const float df = ellipsoidSdf(p, prim.a, prim.ra, prim.ell);
            // the union radius with the body follows the node's blend factor and is weighted
            // smoothly over all nearby features: taking the nearest feature's radius made the
            // field kink where two features are equally far (visible crease lines)
            const float ki = rf * (0.9f + 2.f * std::fmax(0.f, prim.blend - 0.2f));
            const float w = std::exp(-std::fmax(df, 0.f) / (0.5f * rf + 1e-6f));
            overKw += w * ki;
            overW += w;
            dOver = sminK(dOver, df, 0.5f * rf);
            continue;
        }
        const bool keratin = isKeratinPart(prim.part);
        // per-node blend factor (SkeletonNode::blend): < 1 keeps e.g. the face crisp
        const float kSkin = an.skinBlendK * prim.blend;
        float& dS = tissueBody && (prim.part == BodyPart::Head || prim.part == BodyPart::Hair) ? dHead : dSkin;
        if (prim.capsule) {
            const float pd = capsuleSdf(p, prim.a, prim.b, prim.ra, prim.rb);
            dS = sminK(dS, pd, kSkin);
            const float pm = muscleCapsuleSdf(p, prim.a, prim.b, prim.ra, prim.rb);
            dMuscle = keratin ? std::fmin(dMuscle, pm) // keratin stays sharp (k ~ 0)
                              : sminK(dMuscle, pm, an.muscleBlendK * prim.blend);
        } else {
            float pd = ellipsoidSdf(p, prim.a, prim.ra, prim.ell);
            // gravity sag: only the belly of the torso hangs (it used to inflate everything
            // near the ground -> puddles around the feet)
            if (prim.part == BodyPart::Torso && an.sagAmp > 0.f) {
                const float under = fuhgl::math::smoothstep(
                    0.2f, -0.6f, (p.y - prim.a.y) / std::fmax(1e-4f, prim.ra * prim.ell.y));
                pd -= an.sagAmp * under *
                      std::exp(-std::fmax(0.f, p.y) / std::fmax(1e-3f, an.sagHeight));
            }
            dS = sminK(dS, pd, kSkin);
            const float pb = keratin ? pd // horn/claw anchors at full radius, hard union
                                     : ellipsoidSdf(p, prim.a, prim.ra * an.boneRadiusScale,
                                                    prim.ell);
            dBone = keratin ? std::fmin(dBone, pb) : sminK(dBone, pb, an.boneBlendK);
        }
    }
    if (!skinView) { // ecorche / skeleton views of a tissue body
        if (tBoneCarve < 1e8f) tBone = -sminK(-tBone, tBoneCarve, 0.3f * an.boneBlendK);
        float d = tBone;
        if (an.view == AnatomyView::Muscles) d = sminK(tMuscle, tBone, 0.3f * an.muscleBlendK);
        return d;
    }
    if (loft) {
        // lofted skin: trunk + limb tubes, transition shapes, hands and feet (measured
        // surface: no fat offset)
        float dl = loftSdf(*loft, skel, p);
        if (tShape < 1e8f) dl = sminK(dl, tShape, loft->shapeK);
        if (tEnd < 1e8f) dl = sminK(dl, tEnd, loft->endK);
        dSkin = sminK(dSkin, dl, an.skinBlendK);
    } else {
    tSkin = sminK(tSkin, tLimb[2], 1.f * tissueK);
    tSkin = sminK(tSkin, tLimb[3], 1.f * tissueK);
    tSkin = sminK(tSkin, tLimb[0], 0.5f * tissueK);
    tSkin = sminK(tSkin, tLimb[1], 0.5f * tissueK);
    if (tSkin < 1e8f || tBoneHull < 1e8f || tFat < 1e8f) {
        // skin over the tissue body: smooth hull of the muscles, subcutaneous bones (skull,
        // clavicles, iliac crest, knees, shins, ankles) and fat pads, plus the fat layer
        float tb = sminK(tSkin, tFat, tissueK);
        tb = sminK(tb, tBoneHull, 0.6f * tissueK);
        dSkin = sminK(dSkin, tb, an.skinBlendK);
        // (deep bones and head tissue stay out of the surface; the hull already holds the muscles)
        dBone = sminK(dBone, tBoneHull, an.boneBlendK);
    }
    dSkin -= an.fatThickness; // subcutaneous fat layer
    }
    // the sculpted head already is the skin surface (no fat offset: it thickened ears, nose
    // and skull ~8 mm all around)
    if (dHead < 1e8f) dSkin = sminK(dSkin, dHead, 0.4f * an.skinBlendK); // crisp jaw line over the neck
    float dFlesh = sminK(dMuscle, dSkin, an.muscleBlendK);
    // zombie mode: rotten wounds carve the flesh layers; the bone layer stays and shows
    if (an.woundDepth > 0.f) dFlesh += an.woundDepth * woundMask(an, p, nz);
    float d = sminK(dBone, dFlesh, an.skinBlendK * 0.5f);
    // carved features (smooth subtraction), then the eyeballs on top
    if (dCarve < 1e8f) d = -sminK(-d, dCarve, carveK);
    if (dOver < 1e8f) {
        const float overK = overW > 1e-30f ? overKw / overW : 0.f;
        d = sminK(d, dOver, std::fmin(overK, 0.3f * an.skinBlendK));
    }
    if (dLate < 1e8f) d = -sminK(-d, dLate, lateK);
    if (dEye < 1e8f) d = sminK(d, dEye, std::fmin(eyeK, 0.1f * an.skinBlendK));
    if (cheekHollow < 1e8f) {
        // A hollow cheek is an indentation, never a hole through skull.
        const float intact = d;
        d = std::fmax(intact, std::fmin(std::fmax(intact, -cheekHollow), tBone));
    }
    if (wound < 1e8f) {
        const float intact = d;
        if (tBoneCarve < 1e8f) tBone = -sminK(-tBone, tBoneCarve, 0.3f * an.boneBlendK);
        // CSG: skin minus wound, then the remaining fat, muscle and true bone.
        // Intersect with the intact body to prevent hidden anatomy protruding
        // through undamaged skin, and never fill the skull's anatomical openings.
        const float fat = std::fmax(tFat, -fatCut);
        float muscle = std::fmax(tMuscle, -muscleCut);
        // Only evaluate individual fibre bundles near an open muscle cut.
        // Each candidate is restricted to its own underlying posed capsule.
        if (wound < 0.f && intact < 0.01f && tMuscle < 0.01f) {
            const float decay = clamp01(an.woundDepth / (0.22f * std::fmax(0.02f, skel.nodes[0].radius)));
            for (const auto& prim : skel.prims()) {
                if (prim.layer != TissueLayer::Muscle || !prim.capsule || prim.carve) continue;
                if (p.x < prim.aabbMin.x || p.x > prim.aabbMax.x ||
                    p.y < prim.aabbMin.y || p.y > prim.aabbMax.y ||
                    p.z < prim.aabbMin.z || p.z > prim.aabbMax.z) continue;
                muscle = std::fmin(muscle, frayedMuscleDistance(prim, p, tissueDistance(prim, p),
                                                                muscleCut, decay, nz));
            }
        }
        // Tendons are existing attachment sections of muscles, not added
        // strands: the less aggressive cutter retains only these sections.
        const float tendon = std::fmax(tTendon, -tendonCut);
        const float flap = woundFlapDistance(intact, wound, flapCut);
        const float retained = std::fmin(flap, std::fmin(tBone, std::fmin(fat, std::fmin(muscle, tendon))));
        d = std::fmax(intact, std::fmin(std::fmax(intact, -wound), retained));
    }
    if (dBoneX < 1e8f) d = std::fmin(d, dBoneX);
    // skin sheets between joints (wing membranes): thin, joined to their bones with a small radius
    if (!skel.membranes.empty()) d = sminK(d, membraneSdf(skel, p), 0.2f * an.skinBlendK);
    // fine detail modulated directly into the field: simplex fBm folds + worley scale cones
    if (an.detailAmp != 0.f)
        d += an.detailAmp * nz.fbm3(p.x * an.detailFreq, p.y * an.detailFreq, p.z * an.detailFreq,
                                    an.detailOctaves, Noise::Base::Simplex);
    if (an.scaleAmp != 0.f) {
        const float w = worley3(p * an.scaleFreq, an.seed);
        d -= an.scaleAmp * std::pow(clamp01(1.f - w), 2.f);
    }
    return d;
}

float surfaceMargin(const Anatomy& an) {
    return 0.25f + an.skinBlendK + an.fatThickness + an.sagAmp + 2.f * (an.detailAmp + an.scaleAmp);
}

} // namespace

float anatomySdf(const Skeleton& skel, const Anatomy& an, const Vec3& p) {
    const Noise nz(an.seed);
    return anatomySdfImpl(skel, an, p, nz);
}

AnatomyField::AnatomyField(const Skeleton& skel, const Anatomy& an)
    : skel_(&skel), an_(an), noise_(an.seed) {}

float AnatomyField::operator()(const Vec3& p) const {
    return anatomySdfImpl(*skel_, an_, p, noise_);
}

Vec3 AnatomyField::gradient(const Vec3& p, float h) const {
    // tetrahedral stencil: 4 evaluations instead of 6 (central differences)
    const Vec3 k0{1.f, -1.f, -1.f}, k1{-1.f, -1.f, 1.f}, k2{-1.f, 1.f, -1.f}, k3{1.f, 1.f, 1.f};
    const float f0 = (*this)(p + k0 * h), f1 = (*this)(p + k1 * h);
    const float f2 = (*this)(p + k2 * h), f3 = (*this)(p + k3 * h);
    return (k0 * f0 + k1 * f1 + k2 * f2 + k3 * f3) * (0.25f / h);
}

// --- 3. surface extraction & masks --------------------------------------------------

namespace {

SurfaceMasks extractSurfaceImpl(const Skeleton& skel, const Anatomy& an, int resolution,
                                const Vec3& baseColor, const Vec3* rMin, const Vec3* rMax) {
    SurfaceMasks out;
    if (!skel.finalized() || resolution < 8) return out;
    skel.bounds(out.bmin, out.bmax);
    const float margin = surfaceMargin(an);
    out.bmin = out.bmin - Vec3{margin, margin, margin};
    out.bmax = out.bmax + Vec3{margin, margin, margin};
    const Noise nz(an.seed);
    const auto field = [&](const Vec3& p) { return anatomySdfImpl(skel, an, p, nz); };
    // the sampled box: whole body, or the detail region clipped to it (uvs keep the body's
    // frame/bounds, so baked/painted colors match the full-body mesh)
    Vec3 gmin = out.bmin, gmax = out.bmax;
    if (rMin && rMax) {
        gmin = {std::fmax(gmin.x, rMin->x), std::fmax(gmin.y, rMin->y), std::fmax(gmin.z, rMin->z)};
        gmax = {std::fmin(gmax.x, rMax->x), std::fmin(gmax.y, rMax->y), std::fmin(gmax.z, rMax->z)};
        if (gmax.x <= gmin.x || gmax.y <= gmin.y || gmax.z <= gmin.z) return out;
    }
    // cubic voxels: the grid resolution applies to the longest side of the sampled box
    const Vec3 ext = gmax - gmin;
    const float maxExt = std::fmax(ext.x, std::fmax(ext.y, ext.z));
    const auto cells = [&](float e) {
        return std::max(8, static_cast<int>(std::ceil(resolution * e / maxExt)));
    };
    const VolumeGrid grid =
        sampleFieldAdaptive(field, gmin, gmax, cells(ext.x), cells(ext.y), cells(ext.z));
    out.mesh = marchingCubes(grid, 0.f, baseColor);
    if (out.mesh.indices.empty()) return out;

    // per-vertex analytic data: gradient normals, Laplacian curvature, material from the
    // nearest prim, curvature shading in the color channel, cylindrical UVs (seamless in u,
    // around the body axis through the torso — the same mapping bakeMaterial() uses)
    const BodyFrame frame = bodyFrameOf(skel);
    const float h = maxExt / static_cast<float>(resolution - 1);
    out.curvature.assign(out.mesh.vertexCount(), 0.f);
    out.material.assign(out.mesh.vertexCount(), 0);
    for (std::uint32_t i = 0; i < out.mesh.vertexCount(); ++i) {
        float* v = &out.mesh.vertices[i * 11];
        const Vec3 p{v[0], v[1], v[2]};
        Vec3 n = sdfGradient(field, p, h * 0.5f);
        const float nl = fuhgl::math::length(n);
        n = nl > 1e-9f ? n / nl : Vec3{0.f, 1.f, 0.f};
        const float H = 0.5f * sdfLaplacian(field, p, h); // ~mean curvature, <0 concave
        out.curvature[i] = H;
        // concave creases darken; convex areas stay at 1 (thin limbs used to be brightened
        // up to 2x, which washed every creature out to white and amplified detail noise)
        const float shade = fuhgl::math::clamp(1.f + 3.f * H * h, 0.35f, 1.f);
        v[3] = n.x; v[4] = n.y; v[5] = n.z;
        v[6] = baseColor.x * shade;
        v[7] = baseColor.y * shade;
        v[8] = baseColor.z * shade;
        cylUv(frame, out.bmin, out.bmax, p, v[9], v[10]);
        const int np = nearestPrim(skel, p);
        out.material[i] = np >= 0 ? static_cast<std::uint8_t>(materialOf(skel.prims()[np].part)) : 0;
    }
    return out;
}

} // namespace

SurfaceMasks extractSurface(const Skeleton& skel, const Anatomy& an, int resolution,
                            const Vec3& baseColor) {
    return extractSurfaceImpl(skel, an, resolution, baseColor, nullptr, nullptr);
}

SurfaceMasks extractSurfaceRegion(const Skeleton& skel, const Anatomy& an, int resolution,
                                  const Vec3& regionMin, const Vec3& regionMax, const Vec3& baseColor) {
    return extractSurfaceImpl(skel, an, resolution, baseColor, &regionMin, &regionMax);
}

// --- 4. UV-free texturing & materiality ---------------------------------------------

BiomeInfo biomeInfo(CreatureBiome b) {
    switch (b) {
        // ochre/beige sand, hot + dry, sparse low vegetation
        case CreatureBiome::Desert:         return {b, {0.76f, 0.62f, 0.40f}, 0.08f, 0.95f, 0.15f, false, false};
        // dry grassland with tall vertical stalks, hot
        case CreatureBiome::Savanna:        return {b, {0.72f, 0.60f, 0.35f}, 0.25f, 0.85f, 0.50f, true, false};
        // moss green / bark brown, temperate + humid, dense canopy
        case CreatureBiome::TemperateForest:return {b, {0.32f, 0.38f, 0.22f}, 0.65f, 0.50f, 0.80f, false, false};
        // deep saturated green, hot + very humid, dense dappled vegetation
        case CreatureBiome::Jungle:         return {b, {0.16f, 0.34f, 0.16f}, 0.95f, 0.95f, 1.00f, false, false};
        // white/blue-grey snow, cold + dry
        case CreatureBiome::Tundra:         return {b, {0.82f, 0.84f, 0.86f}, 0.35f, 0.08f, 0.20f, false, false};
        // grey rock with sharp edges, cold
        case CreatureBiome::Mountains:      return {b, {0.45f, 0.44f, 0.46f}, 0.40f, 0.25f, 0.30f, false, true};
        // dark olive water/mud, humid
        case CreatureBiome::Swamp:          return {b, {0.30f, 0.32f, 0.20f}, 0.90f, 0.70f, 0.60f, false, false};
        // blue-grey open water, humid, no cover
        case CreatureBiome::CoastalOcean:   return {b, {0.35f, 0.55f, 0.65f}, 0.90f, 0.70f, 0.00f, false, false};
    }
    return {b, {0.5f, 0.5f, 0.5f}, 0.5f, 0.5f, 0.5f, false, false};
}

Palette derivePalette(const Ecology& eco) {
    const BiomeInfo bi = biomeInfo(eco.biome);
    Palette pal;
    // 1. background matching: base color = dominant color of the spawn biome
    Hsv base = rgbToHsv(bi.baseColor);
    // Gloger's rule: the warmer AND more humid, the darker and more saturated the pigments
    const float gh = clamp01(bi.temperature * bi.humidity);
    base.s = clamp01(base.s * lerpF(0.65f, 1.30f, gh));
    base.v = clamp01(base.v * lerpF(1.20f, 0.78f, gh));
    // 2. aposematism vs. camouflage: small toxic animals invert the camouflage rule
    const bool toxicSmall = eco.toxic && eco.bodyMassKg < 15.f;
    const bool largeHerbivore = eco.diet != Diet::Carnivore && eco.bodyMassKg > 100.f;
    if (toxicSmall) {
        base.v = 0.08f; // near-black base ...
        base.s = 0.10f;
    } else if (largeHerbivore) {
        base.s *= 0.5f; // ... large herbivores get muted, desaturated earth tones
        base.v = clamp01(base.v * 0.9f + 0.1f);
    }
    // nocturnal: shift into the cool spectrum (blue-grey/violet), much lower brightness
    if (eco.nocturnal) {
        base.h = lerpF(base.h, 232.f, 0.55f);
        base.v *= 0.5f;
        base.s *= 0.8f;
    }
    base.s = clamp01(base.s);
    base.v = clamp01(base.v);
    // 3. HSV harmony rules: belly / pattern / accent
    Hsv belly = base;
    belly.h = std::fmod(base.h + 5.f, 360.f);
    belly.s = clamp01(base.s * 0.5f); // half saturation ...
    belly.v = 0.8f;                   // ... much brighter
    Hsv pat;
    pat.h = std::fmod(base.h + 15.f, 360.f); // analogous hue (+10..20 deg)
    pat.s = clamp01(base.s * 1.1f + 0.05f);
    pat.v = 0.15f;                       // dark variant (light variant: 0.85)
    if (toxicSmall) {                    // warning colors: max saturation, hard contrast
        pat.h = (eco.bodyMassKg < 5.f) ? 5.f : 50.f; // red or yellow
        pat.s = 1.f;
        pat.v = 0.95f;
    }
    Hsv accent;
    accent.h = std::fmod(base.h + 180.f, 360.f); // complementary
    accent.s = 0.9f;
    accent.v = 0.6f;
    pal.dorsal = hsvToRgb(base);
    pal.ventral = hsvToRgb(belly);
    pal.patternColor = hsvToRgb(pat);
    pal.accent = hsvToRgb(accent);
    pal.keratin = hsvToRgb({30.f, 0.15f, 0.8f});
    // 4. material gloss from humidity: wet (amphibians/reptiles) -> glossy, dry fur -> matte
    pal.roughness = lerpF(0.9f, 0.3f, clamp01(bi.humidity));
    switch (eco.climate) {
        case Climate::Polar:     pal.furDensity = 1.0f; break;
        case Climate::Temperate: pal.furDensity = 0.5f; break;
        case Climate::Tropical:  pal.furDensity = 0.15f; break;
        case Climate::Arid:      pal.furDensity = 0.25f; break;
    }
    return pal;
}

Pattern derivePattern(const Ecology& eco, unsigned seed) {
    const BiomeInfo bi = biomeInfo(eco.biome);
    Pattern pt;
    pt.seed = seed;
    // grid sized so one Gray-Scott feature (~4 cells) is a readable spot/stripe on the body
    // (the 96x192 default produced ~25 spots around the body = 1-2 texel speckle)
    pt.gridU = 40;
    pt.gridV = 80;
    // body size -> feature size: bigger animals get larger, rarer pattern features
    pt.frequencyScale =
        fuhgl::math::clamp(std::pow(50.f / std::fmax(1.f, eco.bodyMassKg), 0.2f), 0.5f, 2.f);
    if (bi.rocky) {
        // sharp rock edges -> Voronoi cell pattern with hard contrast (disruptive coloration)
        pt.mode = PatternMode::VoronoiCells;
        pt.voronoiFreq = 7.f * pt.frequencyScale;
        pt.voronoiContrast = 0.06f;
    } else if (bi.vegetation > 0.75f) {
        // dense vegetation, leaf-shadow dappling -> spots/rosettes break up the silhouette
        pt.mode = PatternMode::ReactionDiffusion;
        pt.feed = 0.030f; pt.kill = 0.062f; // leopard/cheetah spots
    } else if (bi.verticalStalks) {
        // tall grass/reeds -> stretch the pattern vertically into stripes
        pt.mode = PatternMode::ReactionDiffusion;
        pt.feed = 0.029f; pt.kill = 0.057f; // zebra/tiger stripes
        pt.anisotropy = 2.5f;
    } else if (bi.vegetation > 0.45f) {
        pt.mode = PatternMode::ReactionDiffusion;
        pt.feed = 0.055f; pt.kill = 0.062f; // coral/labyrinth
    } else if (bi.humidity > 0.6f && bi.vegetation > 0.3f) {
        pt.mode = PatternMode::ReactionDiffusion;
        pt.feed = 0.014f; pt.kill = 0.054f; // giraffe networks
    } else {
        // open terrain (desert/ocean/tundra): no sharp shadows -> soft countershading + grain
        pt.mode = PatternMode::CountershadingOnly;
        pt.strength = 0.f;
    }
    pt.murrayCoupling = true; // thin parts (tail) -> rings, wide torso -> spots (Murray's law)
    return pt;
}

std::vector<float> reactionDiffusion(const Pattern& pt) {
    const int W = std::max(8, pt.gridU);
    const int H = std::max(8, pt.gridV);
    std::vector<float> U(static_cast<std::size_t>(W) * H, 1.f);
    std::vector<float> V(static_cast<std::size_t>(W) * H, 0.f);
    std::vector<float> U2(U.size()), V2(V.size());
    // seed: jitter everywhere + a few blobs of V
    const Noise nz(pt.seed);
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i)
            V[static_cast<std::size_t>(j) * W + i] =
                clamp01(0.1f * nz.simplex2(i * 0.35f, j * 0.35f));
    const int blobs = 3 + (W * H) / 300; // enough nuclei for the pattern to fill the grid
    for (int b = 0; b < blobs; ++b) {
        // uniformly hashed nuclei (simplex at integer-ish inputs clustered them in the middle)
        // with the classic Pearson seed U = 0.5, V = 0.25 — a pure V bump on U = 1 lets the
        // spot regime (f = 0.035, k = 0.065) die out completely
        const int bi = static_cast<int>(hash01(pt.seed, 2u * b) * W) % W;
        const int bj = static_cast<int>(hash01(pt.seed, 2u * b + 1u) * H) % H;
        for (int dj = -2; dj <= 2; ++dj)
            for (int di = -2; di <= 2; ++di) {
                const int i = (bi + di + W) % W, j = fuhgl::math::clamp(bj + dj, 0, H - 1);
                U[static_cast<std::size_t>(j) * W + i] = 0.5f;
                V[static_cast<std::size_t>(j) * W + i] = 0.25f;
            }
    }
    // Gray-Scott explicit Euler on the cylindrical domain: periodic in u (seamless wrap),
    // clamped in v; anisotropy > 1 weakens the v-diffusion -> stripes along the body axis
    const float wv = 1.f / std::fmax(0.25f, pt.anisotropy);
    for (int it = 0; it < pt.iterations; ++it) {
        for (int j = 0; j < H; ++j) {
            for (int i = 0; i < W; ++i) {
                const std::size_t c = static_cast<std::size_t>(j) * W + i;
                const float Uc = U[c], Vc = V[c];
                const float ul = U[c - (i > 0 ? 1 : -(W - 1))]; // wrap in u
                const float ur = U[c + (i < W - 1 ? 1 : -(W - 1))];
                const float uu = U[static_cast<std::size_t>(std::max(0, j - 1)) * W + i];
                const float ud = U[static_cast<std::size_t>(std::min(H - 1, j + 1)) * W + i];
                const float lapU = (ul + ur - 2.f * Uc) + wv * (uu + ud - 2.f * Uc);
                const float vl = V[c - (i > 0 ? 1 : -(W - 1))];
                const float vr = V[c + (i < W - 1 ? 1 : -(W - 1))];
                const float vu = V[static_cast<std::size_t>(std::max(0, j - 1)) * W + i];
                const float vd = V[static_cast<std::size_t>(std::min(H - 1, j + 1)) * W + i];
                const float lapV = (vl + vr - 2.f * Vc) + wv * (vu + vd - 2.f * Vc);
                U2[c] = fuhgl::math::clamp(Uc + pt.diffU * lapU - Uc * Vc * Vc +
                                           pt.feed * (1.f - Uc), 0.f, 1.f);
                V2[c] = fuhgl::math::clamp(Vc + pt.diffV * lapV + Uc * Vc * Vc -
                                           (pt.feed + pt.kill) * Vc, 0.f, 1.f);
            }
        }
        U.swap(U2);
        V.swap(V2);
    }
    // normalize V by its max so the threshold is relative (robust across F/k choices)
    float vmax = 1e-6f;
    for (float v : V) vmax = std::fmax(vmax, v);
    std::vector<float> mask(U.size());
    for (std::size_t c = 0; c < U.size(); ++c)
        mask[c] = fuhgl::math::smoothstep(pt.threshold - pt.softness,
                                          pt.threshold + pt.softness, V[c] / vmax);
    return mask;
}

namespace {

/// @brief Everything the albedo evaluation needs (shared by the texel bake and the
/// per-vertex paint, so both produce identical colors).
struct ShadeCtx {
    const Skeleton* skel = nullptr;
    const Anatomy* an = nullptr;
    const Palette* pal = nullptr;
    const Pattern* pt = nullptr;
    const Noise* nz = nullptr;
    std::function<float(const Vec3&)> field;
    std::vector<float> pat; // Gray-Scott mask (RD mode)
    int PW = 8, PH = 8;
    float bodyR = 1.f;      // torso radius (Murray coupling reference)
    float h = 0.01f;        // finite-difference step
    bool curvatureTerm = true;
    WoundShader wounds;     // large open zombie wounds
};

/// @brief Bilinear sample of the pattern grid: periodic in u, mirrored ("ping-pong") in v so
/// scaled lookups never clamp into a smeared last row.
float samplePattern(const ShadeCtx& c, float u, float v) {
    const auto pingpong = [](float x) {
        const float m = std::fmod(std::fabs(x), 2.f);
        return m > 1.f ? 2.f - m : m;
    };
    const float fu = (u - std::floor(u)) * c.PW - 0.5f;
    const float fv = pingpong(v) * (c.PH - 1);
    const int i0 = static_cast<int>(std::floor(fu));
    const int j0 = std::min(c.PH - 1, static_cast<int>(std::floor(fv)));
    const float tu = fu - i0, tv = fv - j0;
    const int ia = (i0 % c.PW + c.PW) % c.PW, ib = (ia + 1) % c.PW;
    const int ja = j0, jb = std::min(c.PH - 1, j0 + 1);
    const auto at = [&](int i, int j) { return c.pat[static_cast<std::size_t>(j) * c.PW + i]; };
    return lerpF(lerpF(at(ia, ja), at(ib, ja), tu), lerpF(at(ia, jb), at(ib, jb), tu), tv);
}

/// @brief Albedo + material + bump height at surface point ps with cylinder coords (u, v).
void shadeAt(const ShadeCtx& c, const Vec3& ps, float u, float v, Vec3& colOut,
             SurfaceMaterial& matOut, float& hgtOut) {
    const Anatomy& an = *c.an;
    const Palette& pal = *c.pal;
    const Pattern& pt = *c.pt;
    const Noise& nz = *c.nz;
    // nearest prim: material mask + local part radius (Murray's-law coupling)
    const int np = nearestPrim(*c.skel, ps);
    SurfaceMaterial mat = SurfaceMaterial::Skin;
    BodyPart part = BodyPart::Torso;
    float localR = c.bodyR;
    if (np >= 0) {
        const Skeleton::Prim& prim = c.skel->prims()[np];
        mat = materialOf(prim.part);
        part = prim.part;
        localR = prim.capsule ? 0.5f * (prim.ra + prim.rb) : prim.ra;
    }
    // Murray's law: thin parts (tail) sample the pattern faster along the body axis -> rings
    const float murrayF = pt.murrayCoupling
                              ? 1.f + 2.5f * std::pow(clamp01(1.f - localR / c.bodyR), 1.5f)
                              : 1.f;
    float m = 0.f;
    if (pt.mode == PatternMode::ReactionDiffusion && !c.pat.empty()) {
        // integer repeats around the body keep the u seam closed
        const float kU = std::fmax(1.f, std::round(pt.frequencyScale));
        m = samplePattern(c, u * kU, v * pt.frequencyScale * murrayF);
    } else if (pt.mode == PatternMode::VoronoiCells) {
        m = fuhgl::math::smoothstep(0.f, pt.voronoiContrast,
                                    worleyRidged3(ps * pt.voronoiFreq, an.seed));
    }
    m *= pt.strength;
    // countershading: dark back, light belly — from the surface normal's up component
    Vec3 col = pal.dorsal;
    if (pt.countershading) {
        Vec3 n = sdfGradient(c.field, ps, c.h);
        const float nl = fuhgl::math::length(n);
        const float ny = nl > 1e-9f ? n.y / nl : 0.f;
        col = fuhgl::math::lerp(pal.ventral, pal.dorsal, fuhgl::math::smoothstep(-0.35f, 0.25f, ny));
    }
    col = fuhgl::math::lerp(col, pal.patternColor, m);
    if (c.curvatureTerm && pt.curvatureDarkening > 0.f) {
        // coarser stencil: creases between folds, not the per-texel detail noise
        const float hc = 3.f * c.h;
        const float H = 0.5f * sdfLaplacian(c.field, ps, hc);
        col = col * fuhgl::math::clamp(1.f - pt.curvatureDarkening * std::fmax(0.f, -H) * hc,
                                       0.35f, 1.f);
    }
    const float var = 0.88f + 0.24f * nz.fbm3(ps.x * 2.f, ps.y * 2.f, ps.z * 2.f, 2,
                                              Noise::Base::Simplex);
    // material transitions: keratin (horns/hooves), accent eyes (<= a few % of the surface)
    const int boneNode = (part == BodyPart::Bone && np >= 0) ? c.skel->prims()[np].node : c.wounds.boneAt(ps);
    if (boneNode >= 0) {
        part = BodyPart::Bone;
        col = boneColor(*c.skel, boneNode, ps, nz.fbm3(ps.x * 30.f, ps.y * 30.f, ps.z * 30.f, 2, Noise::Base::Simplex));
    }
    else if (mat == SurfaceMaterial::Keratin) col = pal.keratin * (0.9f + 0.2f * var);
    else if (mat == SurfaceMaterial::Eye) col = pal.accent * (0.9f + 0.2f * var);
    else col = col * var;
    // zombie overlays: necrotic blotches, open wounds (raw flesh), dried blood
    const float lf = an.detailFreq * 0.22f;
    if (pal.rot > 0.f && mat != SurfaceMaterial::Eye) {
        const float r = 0.5f + 0.5f * nz.fbm3(ps.x * lf + 3.1f, ps.y * lf, ps.z * lf - 7.7f, 3,
                                              Noise::Base::Simplex);
        const float t = 0.62f - 0.3f * pal.rot;
        const float rm = fuhgl::math::smoothstep(t, t + 0.12f, r);
        col = fuhgl::math::lerp(col, pal.rotColor * (0.8f + 0.4f * var), 0.85f * rm);
    }
    if (part != BodyPart::Bone) c.wounds.shade(ps, (var - 0.88f) / 0.12f, col);
    const float wm = woundMask(an, ps, nz);
    if (wm > 0.f) {
        const float deep = fuhgl::math::smoothstep(0.55f, 0.95f, wm);
        Vec3 flesh = fuhgl::math::lerp(pal.woundColor, pal.woundColor * 0.35f, deep);
        col = fuhgl::math::lerp(col, flesh, fuhgl::math::smoothstep(0.05f, 0.4f, wm));
    }
    if (pal.blood > 0.f && mat != SurfaceMaterial::Eye) {
        float boost = 0.1f;
        if (part == BodyPart::Jaw || part == BodyPart::Hand) boost = 1.f;
        else if (part == BodyPart::Head || part == BodyPart::Foot || part == BodyPart::Neck) boost = 0.6f;
        const float b = 0.5f + 0.5f * nz.fbm3(ps.x * lf * 3.f - 5.3f, ps.y * lf * 3.f + 1.7f,
                                              ps.z * lf * 3.f, 3, Noise::Base::Simplex);
        const float t = 0.78f - 0.28f * pal.blood * boost;
        const float bm = fuhgl::math::smoothstep(t, t + 0.05f, b);
        col = fuhgl::math::lerp(col, pal.bloodColor * (0.8f + 0.3f * var), 0.9f * bm);
    }
    const float w = worley3(ps * an.scaleFreq, an.seed);
    const float groove = fuhgl::math::smoothstep(0.10f, 0.38f, w);
    hgtOut = 0.25f * nz.fbm3(ps.x * an.detailFreq * 1.3f, ps.y * an.detailFreq * 1.3f,
                             ps.z * an.detailFreq * 1.3f, 3, Noise::Base::Simplex) +
             (an.scaleAmp > 0.f ? 0.5f * groove : 0.f) + // scale grooves only on scaly skin
             pal.furDensity * 0.15f * nz.fbm3(ps.x * an.detailFreq * 2.f, ps.y * an.detailFreq * 2.f,
                                              ps.z * an.detailFreq * 2.f, 2, Noise::Base::Simplex) -
             0.6f * wm;
    colOut = col;
    matOut = mat;
}

ShadeCtx makeShadeCtx(const Skeleton& skel, const Anatomy& an, const Palette& pal,
                      const Pattern& pt, const Noise& nz, float h) {
    ShadeCtx c;
    c.skel = &skel;
    c.an = &an;
    c.pal = &pal;
    c.pt = &pt;
    c.nz = &nz;
    c.field = [&skel, &an, &nz](const Vec3& p) { return anatomySdfImpl(skel, an, p, nz); };
    if (pt.mode == PatternMode::ReactionDiffusion && pt.strength > 0.f) c.pat = reactionDiffusion(pt);
    c.PW = std::max(8, pt.gridU);
    c.PH = std::max(8, pt.gridV);
    c.bodyR = skel.nodes.empty() ? 1.f : std::fmax(1e-3f, skel.nodes[0].radius);
    c.h = h;
    c.wounds.init(skel, an);
    return c;
}

} // namespace

BakedMaps bakeMaterial(const Skeleton& skel, const Anatomy& an, const Palette& pal,
                       const Pattern& pt, int size) {
    BakedMaps out;
    if (!skel.finalized() || size < 8) return out;
    skel.bounds(out.bmin, out.bmax);
    const float margin = surfaceMargin(an);
    out.bmin = out.bmin - Vec3{margin, margin, margin};
    out.bmax = out.bmax + Vec3{margin, margin, margin};
    const int S = size;
    out.size = S;
    out.albedo.assign(static_cast<std::size_t>(S) * S * 4, 0);
    out.normal.assign(static_cast<std::size_t>(S) * S * 4, 0);
    out.material.assign(static_cast<std::size_t>(S) * S, 0);
    std::vector<float> height(static_cast<std::size_t>(S) * S, 0.f);

    const Noise nz(an.seed);
    const Vec3 ext = out.bmax - out.bmin;
    const float maxExt = std::fmax(ext.x, std::fmax(ext.y, ext.z));
    const ShadeCtx ctx = makeShadeCtx(skel, an, pal, pt, nz, std::fmax(1e-3f, maxExt / S));
    const BodyFrame frame = bodyFrameOf(skel);
    const float maxR = 0.75f * maxExt;

    // surface point of texel (u, v): ray from the body axis (through the torso center —
    // it used to start at y = 0, below the body, so half the texels missed it) outward,
    // bisected on the SDF; all noise is evaluated at the true 3D object-space point
    const auto surfacePoint = [&](float u, float v, Vec3& ps) {
        Vec3 o, dir;
        cylRay(frame, out.bmin, out.bmax, u, v, o, dir);
        float tIn = -1.f, tOut = -1.f;
        if (ctx.field(o) < 0.f) tIn = 0.f;
        const int steps = 48;
        const float step = maxR / steps;
        for (int s = 1; s <= steps && tOut < 0.f; ++s) {
            const float t = s * step;
            const float f = ctx.field(o + dir * t);
            if (tIn < 0.f && f < 0.f) tIn = t;
            if (tIn >= 0.f && f >= 0.f) tOut = t;
        }
        if (tIn < 0.f) { ps = o + dir * (0.3f * maxR); return; } // ray misses the body
        if (tOut < 0.f) tOut = tIn + step;
        for (int it = 0; it < 16; ++it) { // bisection
            const float tm = 0.5f * (tIn + tOut);
            if (ctx.field(o + dir * tm) < 0.f) tIn = tm; else tOut = tm;
        }
        ps = o + dir * (0.5f * (tIn + tOut));
    };

    for (int j = 0; j < S; ++j) {
        const float v = (j + 0.5f) / S;
        for (int i = 0; i < S; ++i) {
            const float u = (i + 0.5f) / S;
            Vec3 ps;
            surfacePoint(u, v, ps);
            Vec3 col;
            SurfaceMaterial mat;
            float hgt;
            shadeAt(ctx, ps, u, v, col, mat, hgt);
            const std::size_t idx = static_cast<std::size_t>(j) * S + i;
            height[idx] = hgt;
            unsigned char* o = &out.albedo[idx * 4];
            o[0] = static_cast<unsigned char>(clamp01(col.x) * 255.f);
            o[1] = static_cast<unsigned char>(clamp01(col.y) * 255.f);
            o[2] = static_cast<unsigned char>(clamp01(col.z) * 255.f);
            o[3] = 255;
            out.material[idx] = static_cast<unsigned char>(mat);
        }
    }

    // tangent-space normal map from the height grid (u wraps, v clamps)
    for (int j = 0; j < S; ++j)
        for (int i = 0; i < S; ++i) {
            const std::size_t idx = static_cast<std::size_t>(j) * S + i;
            const float hL = height[static_cast<std::size_t>(j) * S + (i - 1 + S) % S];
            const float hR = height[static_cast<std::size_t>(j) * S + (i + 1) % S];
            const float hD = height[static_cast<std::size_t>(std::max(0, j - 1)) * S + i];
            const float hU = height[static_cast<std::size_t>(std::min(S - 1, j + 1)) * S + i];
            // slope per texel scaled to a fixed reference (bump strength independent of the
            // map size); the former 0.5 * size factor turned every body into crumpled paper
            const float k = 0.5f * 4.f * pt.bumpStrength;
            Vec3 n{-(hR - hL) * k, -(hU - hD) * k, 1.f};
            n = n / std::fmax(1e-9f, fuhgl::math::length(n));
            unsigned char* o = &out.normal[idx * 4];
            o[0] = static_cast<unsigned char>(clamp01(n.x * 0.5f + 0.5f) * 255.f);
            o[1] = static_cast<unsigned char>(clamp01(n.y * 0.5f + 0.5f) * 255.f);
            o[2] = static_cast<unsigned char>(clamp01(n.z * 0.5f + 0.5f) * 255.f);
            o[3] = 255;
        }
    return out;
}

void paintSurface(SurfaceMasks& surf, const Skeleton& skel, const Anatomy& an,
                  const Palette& pal, const Pattern& pt) {
    if (!skel.finalized() || surf.mesh.vertexCount() == 0) return;
    const Noise nz(an.seed);
    const Vec3 ext = surf.bmax - surf.bmin;
    const float maxExt = std::fmax(ext.x, std::fmax(ext.y, ext.z));
    ShadeCtx ctx = makeShadeCtx(skel, an, pal, pt, nz, std::fmax(1e-3f, maxExt / 128.f));
    ctx.curvatureTerm = false; // the vertex color already carries the curvature shade
    for (std::uint32_t i = 0; i < surf.mesh.vertexCount(); ++i) {
        float* v = &surf.mesh.vertices[i * 11];
        Vec3 col;
        SurfaceMaterial mat;
        float hgt;
        shadeAt(ctx, {v[0], v[1], v[2]}, v[9], v[10], col, mat, hgt);
        v[6] *= col.x;
        v[7] *= col.y;
        v[8] *= col.z;
    }
}

// --- 5. procedural locomotion & kinematics ------------------------------------------

bool solveTwoBoneIk(const Vec3& root, const Vec3& target, float l1, float l2,
                    const Vec3& bendAxis, Vec3& midOut) {
    const Vec3 toTarget = target - root;
    const float dist = fuhgl::math::length(toTarget);
    if (dist < 1e-6f || l1 < 1e-6f || l2 < 1e-6f) return false;
    // clamp to the reachable range (law of cosines needs |l1-l2| <= d <= l1+l2)
    const float d = fuhgl::math::clamp(dist, std::fabs(l1 - l2) + 1e-4f, l1 + l2 - 1e-4f);
    const Vec3 dir = toTarget / dist;
    const float cosA = fuhgl::math::clamp((l1 * l1 + d * d - l2 * l2) / (2.f * l1 * d), -1.f, 1.f);
    const float alpha = std::acos(cosA);
    Vec3 axis = fuhgl::math::cross(dir, bendAxis);
    if (fuhgl::math::length(axis) < 1e-5f)
        axis = std::fabs(dir.y) < 0.9f ? fuhgl::math::cross(dir, Vec3{0.f, 1.f, 0.f})
                                       : fuhgl::math::cross(dir, Vec3{1.f, 0.f, 0.f});
    const fuhgl::math::Quat q = fuhgl::math::fromAxisAngle(alpha, axis);
    midOut = root + q * dir * l1;
    return true;
}

Gait deriveGait(const Blueprint& bp) {
    Gait g;
    const float mr = std::fmax(0.05f, bp.bodyMassKg) / 20.f; // relative to a 20 kg animal
    g.cycleHz = 1.1f * std::pow(mr, -0.18f);
    g.strideLength = 0.3f * bp.legLength * std::pow(mr, 0.05f); // ~ M^0.3 overall
    g.liftHeight = 0.12f * bp.legLength;
    g.breathHz = 0.35f * std::pow(mr, -0.17f);
    g.breathAmp = 0.015f;
    g.spineWaveAmp = 0.04f * bp.bodyRadius;
    g.spineWaveLength = 1.2f * bp.bodyLength;
    if (bp.legPairs == 0) { // serpentine: lateral undulation is the locomotion
        g.spineWaveAmp = 0.45f * bp.bodyRadius;
        g.spineWaveLength = 0.5f * (bp.bodyLength + bp.tailLength);
    }
    return g;
}

std::vector<Vec3> creatureGaitPose(const Skeleton& skel, const Gait& gait, float time,
                                   const TerrainFn& terrain) {
    const int n = static_cast<int>(skel.nodes.size());
    if (!skel.finalized() || n == 0) return {};
    const TerrainFn terr = terrain ? terrain : TerrainFn([](float, float) { return 0.f; });
    Vec3 dir{gait.moveDir.x, 0.f, gait.moveDir.z};
    if (fuhgl::math::length(dir) < 1e-6f) dir = {0.f, 0.f, 1.f};
    dir = fuhgl::math::normalize(dir);
    const Vec3 up{0.f, 1.f, 0.f};
    std::vector<Vec3> rest(n), pose(n);
    for (int i = 0; i < n; ++i) rest[i] = pose[i] = skel.worldPos(i);
    std::vector<std::vector<int>> children(n);
    for (int i = 0; i < n; ++i)
        if (skel.nodes[i].parent >= 0) children[skel.nodes[i].parent].push_back(i);
    const BodyFrame frame = bodyFrameOf(skel);

    // 1. the body follows the terrain under the root (rest pose stands on y = 0)
    const float rootGround = terr(rest[0].x, rest[0].z);
    for (int i = 0; i < n; ++i) pose[i].y += rootGround;

    const float phase = kTwoPi * gait.cycleHz * time;

    // 2. traveling wave along spine/tail (arc length from the root along the parent chain,
    //    envelope growing toward the tail tip), then breathing of the thorax
    std::vector<float> arc(n, 0.f);
    for (int i = 0; i < n; ++i) {
        const int par = skel.nodes[i].parent;
        arc[i] = par >= 0 ? arc[par] + fuhgl::math::length(skel.nodes[i].offset) : 0.f;
    }
    float tailStart = 1e9f, tailEnd = 0.f;
    for (int i = 0; i < n; ++i)
        if (skel.nodes[i].part == BodyPart::Tail) {
            tailStart = std::fmin(tailStart, arc[i]);
            tailEnd = std::fmax(tailEnd, arc[i]);
        }
    const float waveK = kTwoPi / std::fmax(1e-3f, gait.spineWaveLength);
    const Vec3 side = fuhgl::math::normalize(fuhgl::math::cross(up, dir)); // lateral axis
    for (int i = 0; i < n; ++i) {
        float env = 0.15f; // subtle sway on the spine
        if (skel.nodes[i].part == BodyPart::Tail && tailEnd > tailStart)
            env = std::pow((arc[i] - tailStart) / (tailEnd - tailStart), 1.5f);
        pose[i] += side * (gait.spineWaveAmp * env * std::sin(waveK * arc[i] - phase));
    }
    // breathing: the joints attached to the thorax move radially away from the body axis
    const float breath = gait.breathAmp * std::sin(kTwoPi * gait.breathHz * time);
    if (std::fabs(breath) > 1e-6f) {
        for (int c : children[0]) {
            Vec3 radial = rest[c] - rest[0];
            if (frame.upright) radial.y = 0.f; else radial.z = 0.f;
            pose[c] += radial * breath;
        }
    }

    // 3. leg chains (LegUpper -> LegLower -> Foot)
    struct Leg {
        int up = -1, lo = -1, ft = -1;
        float l1 = 0.f, l2 = 0.f, ang = 0.f;
        bool left = false;
        Vec3 bend, target;
    };
    std::vector<Leg> legs;
    int legIdx = 0;
    for (int i = 0; i < n; ++i) {
        if (skel.nodes[i].part != BodyPart::LegUpper) continue;
        Leg L;
        L.up = i;
        for (int c : children[i])
            if (skel.nodes[c].part == BodyPart::LegLower) { L.lo = c; break; }
        if (L.lo >= 0)
            for (int c : children[L.lo])
                if (skel.nodes[c].part == BodyPart::Foot) { L.ft = c; break; }
        if (L.lo < 0 || L.ft < 0) continue;
        L.left = rest[i].x < rest[0].x;
        const bool hind = rest[i].z <= rest[0].z + 1e-4f;
        // default gait: lateral-sequence walk (LH 0, LF 0.25, RH 0.5, RF 0.75); bipeds L/R
        float ph = !gait.legPhases.empty() ? gait.legPhases[legIdx % gait.legPhases.size()]
                                           : (hind ? 0.f : 0.25f) + (L.left ? 0.f : 0.5f);
        ++legIdx;
        const float limp = L.left == gait.limpLeft ? clamp01(gait.limp) : 0.f;
        ph += 0.08f * limp;
        L.ang = phase + kTwoPi * ph;
        L.l1 = fuhgl::math::length(rest[L.lo] - rest[i]);
        L.l2 = fuhgl::math::length(rest[L.ft] - rest[L.lo]);
        // bend in the rest-pose plane: knees forward, sprawled reptile elbows sideways
        const Vec3 a = rest[L.ft] - rest[i];
        const Vec3 m = rest[L.lo] - rest[i];
        const float aa = fuhgl::math::dot(a, a);
        Vec3 bend = aa > 1e-12f ? m - a * (fuhgl::math::dot(m, a) / aa) : Vec3{0.f, 0.f, 0.f};
        L.bend = fuhgl::math::length(bend) > 1e-5f ? fuhgl::math::normalize(bend) : dir;
        // foothold: rest foot + stride, on the terrain, keeping the rest clearance of the
        // foot node (its center sits above the sole)
        const float stride = gait.strideLength * (1.f - 0.6f * limp);
        const float lift = gait.liftHeight * (1.f - 0.8f * limp);
        L.target = rest[L.ft] + dir * (stride * std::cos(L.ang));
        L.target.y = terr(L.target.x, L.target.z) + rest[L.ft].y +
                     lift * std::fmax(0.f, std::sin(L.ang));
        legs.push_back(L);
    }
    // lower the body until every foothold is reachable (instead of tearing feet off)
    float drop = 0.f;
    for (const Leg& L : legs) {
        const Vec3 root = pose[L.up];
        const float reach = 0.995f * (L.l1 + L.l2);
        const float dx = L.target.x - root.x, dz = L.target.z - root.z;
        const float horiz2 = dx * dx + dz * dz;
        const float vert = root.y - L.target.y;
        const float maxVert = std::sqrt(std::fmax(0.f, reach * reach - horiz2));
        if (vert > maxVert) drop = std::fmax(drop, vert - maxVert);
    }
    if (drop > 0.f)
        for (int i = 0; i < n; ++i) pose[i].y -= drop;

    // 4. IK per leg; children of moved joints (toes, heels) follow rigidly
    std::vector<Vec3> delta(n, Vec3{0.f, 0.f, 0.f});
    std::vector<char> direct(n, 0);
    for (const Leg& L : legs) {
        Vec3 mid;
        if (!solveTwoBoneIk(pose[L.up], L.target, L.l1, L.l2, L.bend, mid)) continue;
        Vec3 toT = L.target - mid;
        const float tl = fuhgl::math::length(toT);
        const Vec3 foot = tl > 1e-6f ? mid + toT * (L.l2 / tl) : L.target;
        delta[L.lo] = mid - pose[L.lo];
        delta[L.ft] = foot - pose[L.ft];
        pose[L.lo] = mid;
        pose[L.ft] = foot;
        direct[L.lo] = direct[L.ft] = 1;
    }

    // 5. free limbs (arms) swing opposite to the same-side leg, rigidly around the shoulder
    const Vec3 swingAxis = side;
    for (int i = 0; i < n; ++i) {
        if (skel.nodes[i].part != BodyPart::ArmUpper) continue;
        const int par = skel.nodes[i].parent;
        if (par >= 0 && skel.nodes[par].part == BodyPart::ArmUpper) continue;
        const bool left = rest[i].x < rest[0].x;
        float legAng = phase + (left ? 0.f : fuhgl::math::kPi);
        for (const Leg& L : legs)
            if (L.left == left) { legAng = L.ang; break; }
        const float swing = gait.armSwing * std::cos(legAng); // same-side leg forward -> arm back
        const fuhgl::math::Quat q = fuhgl::math::fromAxisAngle(swing, swingAxis);
        for (int k = i + 1; k < n; ++k) {
            // descendants of the shoulder (parents precede children)
            int a = skel.nodes[k].parent;
            while (a > i) a = skel.nodes[a].parent;
            if (a != i) continue;
            const Vec3 np = pose[i] + q * (rest[k] - rest[i]);
            delta[k] = np - pose[k];
            pose[k] = np;
            direct[k] = 1;
        }
    }
    for (int i = 0; i < n; ++i) {
        const int par = skel.nodes[i].parent;
        if (direct[i] || par < 0) continue;
        delta[i] = delta[par];
        pose[i] += delta[i];
    }
    return pose;
}

Skeleton applyPose(const Skeleton& skel, const std::vector<Vec3>& pose) {
    Skeleton out = skel;
    const std::size_t nj = skel.finalized() ? static_cast<std::size_t>(skel.jointCount()) : skel.nodes.size();
    if (pose.size() < nj) return out;
    for (std::size_t i = 0; i < nj; ++i) {
        const int par = out.nodes[i].parent;
        out.nodes[i].offset = par >= 0 ? pose[i] - pose[static_cast<std::size_t>(par)] : pose[i];
    }
    if (nj < out.nodes.size()) {
        // tissue (bones, muscles, fat) rides on its joint: rest offset rotated with the joint
        const CreatureRig rig = buildRig(skel);
        const RigPose rp = solveRigPose(rig, pose);
        for (std::size_t i = nj; i < out.nodes.size(); ++i) {
            const int par = out.nodes[i].parent;
            if (par < 0 || static_cast<std::size_t>(par) >= nj) continue;
            out.nodes[i].offset = rp.rot[static_cast<std::size_t>(par)] * (skel.worldPos(static_cast<int>(i)) - skel.worldPos(par));
        }
    }
    out.finalize();
    return out;
}

// --- 7. zombie mode -------------------------------------------------------------------

namespace {

/// @brief Adds a carve node (crater) for a large open wound to `parent`, centred slightly
/// outside the surface point `surf` along `dir`.
int addWoundCarve(Skeleton& s, int parent, const std::string& name, const Vec3& surf, const Vec3& dir,
                  float size, const Vec3& ell = {1.f, 1.f, 1.f}, const Anatomy* probe = nullptr,
                  float depth = 1.f) {
    // Offset along the surface normal, shallow for anatomical tissue, larger for legacy blobs.
    const Vec3 dn = fuhgl::math::normalize(dir);
    const float along = std::fabs(dn.x) * ell.x + std::fabs(dn.y) * ell.y + std::fabs(dn.z) * ell.z;
    Vec3 surface = surf;
    if (probe) {
        // Find the outward zero crossing near the anatomical landmark. The
        // cached prims and positions represent the intact body until the caller finalizes.
        const AnatomyField field(s, *probe);
        float closestCrossing = 1e9f;
        float previous = -size * 1.5f;
        float previousDistance = field(surf + dn * previous);
        for (int step = 1; step <= 24; ++step) {
            const float offset = size * (-1.5f + 3.f * step / 24.f);
            const float distance = field(surf + dn * offset);
            if (previousDistance <= 0.f && distance > 0.f) {
                float lo = previous, hi = offset;
                for (int k = 0; k < 10; ++k) {
                    const float mid = 0.5f * (lo + hi);
                    if (field(surf + dn * mid) < 0.f) lo = mid; else hi = mid;
                }
                const float crossing = 0.5f * (lo + hi);
                // Adjacent limbs may intersect the probe ray. Use the crossing closest
                // to the intended landmark instead of the first surface along the ray.
                if (std::fabs(crossing) < closestCrossing) {
                    closestCrossing = std::fabs(crossing);
                    surface = surf + dn * crossing;
                }
            }
            previous = offset;
            previousDistance = distance;
        }
    }
    // Shallow early-stage wounds remain farther outside the surface. Explicit
    // wound counts retain their topology while growing in depth with decay.
    const float offset = probe ? lerpF(0.65f, 0.10f, clamp01(depth)) : 0.3f;
    const Vec3 c = surface + dn * (offset * size * along);
    const int i = s.addNode(name, parent, c - s.worldPos(parent), size, ell, BodyPart::Torso);
    s.nodes[static_cast<std::size_t>(i)].carve = true;
    s.nodes[static_cast<std::size_t>(i)].wound = true;
    return i;
}

/// @brief Exposed bone chain through world points `pts` (first node unlinked, the rest linked
/// -> Bone capsules between them).
void addBoneChain(Skeleton& s, int parent, const std::string& name, const std::vector<Vec3>& pts, float r) {
    int prev = parent;
    Vec3 prevPos = s.worldPos(parent);
    for (std::size_t k = 0; k < pts.size(); ++k) {
        const int i = s.addNode(name + std::to_string(k), prev, pts[k] - prevPos, r, {1.f, 1.f, 1.f}, BodyPart::Bone);
        if (k == 0) s.nodes[static_cast<std::size_t>(i)].linkToParent = false;
        prev = i;
        prevPos = pts[k];
    }
}

/// @brief Waste the existing human facial features without adding joints.
/// The bone landmarks remain unchanged; side-dependent soft tissue loss and
/// a gaping mouth are driven by the same seed at every decay stage.
void decayHumanFace(Skeleton& s, const ZombieParams& zp) {
    const float decay = clamp01(zp.decay);
    if (!s.loft || decay <= 0.f) return;
    const auto find = [&](const std::string& name) {
        for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
            if (s.nodes[i].name == name) return i;
        return -1;
    };
    const int head = find("head"), slit = find("mouthSlit"), teeth = find("teethUpperR0");
    if (head < 0 || slit < 0 || teeth < 0) return;
    const float radius = s.nodes[head].radius;
    const char damagedSide = hash01(zp.seed, 91u) < 0.5f ? 'L' : 'R';
    const float opening = fuhgl::math::smoothstep(0.12f, 0.9f, decay);
    for (auto& node : s.nodes) {
        if (node.layer != TissueLayer::Body) continue;
        const auto& name = node.name;
        const bool damaged = !name.empty() && name.back() == damagedSide;
        const float sideLoss = damaged ? 1.f : 0.48f;
        if (name == "faceMass") {
            node.ellipsoid.x *= 1.f - 0.055f * decay;
            node.ellipsoid.z *= 1.f - 0.035f * decay;
        } else if (name == "cheekL" || name == "cheekR") {
            node.radius *= 1.f - 0.65f * decay * sideLoss;
            node.offset.z -= 0.07f * radius * decay * sideLoss;
            node.offset.y -= 0.03f * radius * decay * sideLoss;
        } else if (name.rfind("lipUpper", 0) == 0 || name.rfind("lipLower", 0) == 0 ||
                   name.rfind("lipBow", 0) == 0) {
            // The damaged corner recedes more, while the lips retreat away
            // from the existing dental arch rather than inventing new teeth.
            node.radius *= 1.f - (0.24f + 0.45f * sideLoss) * decay;
            const bool lower = name.rfind("lipLower", 0) == 0;
            node.offset.y += (lower ? -0.09f : 0.075f) * radius * opening * sideLoss;
            node.offset.z -= 0.025f * radius * decay * sideLoss;
        } else if (name == "fissureL" || name == "fissureR") {
            node.ellipsoid.y *= 1.f - 0.30f * decay * sideLoss;
        }
    }
    auto& mouth = s.nodes[slit];
    if (opening > 0.f) {
        const int jaw = find("jawHinge");
        if (jaw >= 0)
            rotateSubtree(s, jaw, fuhgl::math::fromAxisAngle(0.20f * opening, {1.f, 0.f, 0.f}));
        // The tooth row is anchored directly to the head. Extend the slit
        // inward to this landmark, preserving the original bone in the CSG.
        mouth.offset.y = lerpF(mouth.offset.y, s.nodes[teeth].offset.y, 0.55f * opening);
        mouth.offset.x += (damagedSide == 'L' ? -1.f : 1.f) * 0.10f * radius * opening;
        mouth.offset.z = lerpF(mouth.offset.z, s.nodes[teeth].offset.z + 0.08f * radius, opening);
        mouth.ellipsoid.y = lerpF(mouth.ellipsoid.y, 0.65f, opening);
        mouth.ellipsoid.z = lerpF(mouth.ellipsoid.z, 1.85f, opening);
        mouth.lateCarve = true;
    }
}

/// @brief Large zombie wounds (skeleton must be finalized; adds nodes, caller re-finalizes):
/// torn chest/flank with ribs, neck bite, torn cheek with teeth (humans), limb stripped to the
/// bone, thigh chunk. Seeded choice and count.
void addBigWounds(Skeleton& s, const ZombieParams& zp) {
    const int count = zombieWoundCount(zp);
    if (count <= 0 || s.nodes.empty()) return;
    const bool upright = s.nodes[0].ellipsoid.y > s.nodes[0].ellipsoid.z;
    const bool anatomical = std::any_of(s.prims().begin(), s.prims().end(), anatomicalBone);
    Anatomy probe;
    const Anatomy* surfaceProbe = nullptr;
    if (anatomical && s.loft) {
        // Loft coefficients scale with stature in human_sheet.cpp.
        const float height = s.loft->blendK / 0.02f;
        probe.skinBlendK = 0.026f * height;
        probe.muscleBlendK = 0.012f * height;
        probe.boneBlendK = 0.004f * height;
        probe.tissueSkinK = 0.7f * probe.skinBlendK;
        probe.sagAmp = probe.detailAmp = probe.scaleAmp = 0.f;
        surfaceProbe = &probe;
    }
    const auto find = [&](const std::string& nm) {
        for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
            if (s.nodes[i].name == nm) return i;
        return -1;
    };
    const unsigned sd = zp.seed * 7919u + 17u;
    const float side = hash01(sd, 1u) < 0.5f ? -1.f : 1.f;
    const std::string sideS = side < 0.f ? "L" : "R", otherS = side < 0.f ? "R" : "L";
    // Anatomical bodies shuffle every region, including the chest. The order
    // depends only on the seed, never decay, so increasing the budget extends
    // a stable sequence (important for fixed-topology morph targets).
    // Preserve the established flank-first order for non-anatomical creatures.
    std::vector<int> kinds = anatomical ? std::vector<int>{0, 1, 2, 3, 4}
                                       : std::vector<int>{1, 2, 3, 4};
    for (int k = static_cast<int>(kinds.size()) - 1; k > 0; --k)
        std::swap(kinds[static_cast<std::size_t>(k)], kinds[static_cast<std::size_t>(static_cast<int>(hash01(sd, 10u + k) * (k + 1)) % (k + 1))]);
    if (!anatomical) kinds.insert(kinds.begin(), 0);
    const float decay = clamp01(zp.decay);
    const auto vary = [&](unsigned key, float lo, float hi) {
        return anatomical ? lerpF(lo, hi, hash01(sd, key)) : 1.f;
    };
    // Size and penetration are decoupled so a broad shallow injury need not
    // expose bone. A separate seed sample preserves identity across decay.
    const auto woundSize = [&](unsigned key) {
        return anatomical ? vary(key, 0.85f, 1.15f) * lerpF(0.72f, 1.f, decay) : 1.f;
    };
    const auto woundDepth = [&](unsigned key) {
        return anatomical ? decay * vary(key, 0.80f, 1.15f) : 1.f;
    };
    int made = 0;
    for (int kind : kinds) {
        if (made >= count) break;
        switch (kind) {
            case 0: { // torn chest (humans) / flank (animals) with exposed ribs
                const SkeletonNode& t = s.nodes[0];
                const Vec3 c = s.worldPos(0);
                const Vec3 R = t.ellipsoid * t.radius;
                const Vec3 dir = upright ? Vec3{side * 0.45f * vary(31u, 0.75f, 1.55f),
                                               -0.25f * vary(32u, 0.45f, 1.10f), 1.f}
                                           : Vec3{side, 0.15f, 0.15f};
                const float size = 0.8f * std::fmin(R.x, std::fmin(R.y, R.z)) * woundSize(33u);
                // large, torn-open chest/flank: wide across the body, flat in depth
                addWoundCarve(s, 0, "woundChest", c + onEllipsoid(dir, R), dir, size,
                              upright ? Vec3{1.2f * vary(34u, 0.75f, 1.25f), 1.4f * vary(35u, 0.75f, 1.25f),
                                             anatomical ? 1.15f : 0.7f} : Vec3{0.7f, 1.2f, 1.6f},
                              surfaceProbe, woundDepth(36u));
                // ribs: arcs around the long axis just under the skin, across the wound
                const Vec3 Ri = R * 0.84f;
                const Vec3 dn = fuhgl::math::normalize(dir);
                for (int k = 0; !anatomical && k < 4; ++k) {
                    std::vector<Vec3> pts;
                    const float off = (static_cast<float>(k) - 1.5f) * 0.55f * size;
                    for (int j = -1; j <= 1; ++j) {
                        const float a = 0.45f * static_cast<float>(j);
                        Vec3 dd;
                        if (upright) { // horizontal arcs around +Y, stacked in y
                            const float az = std::atan2(dn.x, dn.z) + a;
                            dd = Vec3{std::sin(az), 0.f, std::cos(az)};
                            pts.push_back(c + onEllipsoid(dd, Ri) + Vec3{0.f, dn.y * R.y * 0.8f + off, 0.f});
                        } else {          // vertical arcs around +Z, stacked in z
                            const float az = std::atan2(dn.y, dn.x) + a;
                            dd = Vec3{std::cos(az), std::sin(az), 0.f};
                            pts.push_back(c + onEllipsoid(dd, Ri) + Vec3{0.f, 0.f, off});
                        }
                    }
                    addBoneChain(s, 0, "rib" + std::to_string(k) + "_", pts, 0.05f * std::fmin(R.x, R.y));
                }
                ++made;
                break;
            }
            case 1: { // neck / shoulder bite
                const int nk = find("neck");
                if (nk < 0) break;
                const Vec3 c = s.worldPos(nk);
                const Vec3 R = s.nodes[nk].ellipsoid * s.nodes[nk].radius;
                const Vec3 dir = upright ? Vec3{side * 0.9f, 0.1f, 0.45f} : Vec3{side, 0.4f, 0.2f};
                addWoundCarve(s, nk, "woundNeck", c + onEllipsoid(dir, R), dir, 1.1f * s.nodes[nk].radius * woundSize(41u),
                              {1.f, 1.3f * vary(42u, 0.8f, 1.2f), 1.f}, surfaceProbe, woundDepth(43u));
                ++made;
                break;
            }
            case 2: { // torn cheek with teeth (humans) / torn hind thigh (animals)
                const int hd = find("head");
                if (upright && hd >= 0 && find("chin") >= 0) {
                    const float hh = 2.f * s.nodes[hd].radius;
                    const Vec3 hc = s.worldPos(hd);
                    const Vec3 R = s.nodes[hd].ellipsoid * s.nodes[hd].radius;
                    const Vec3 dir{side * 0.75f, -0.35f, 0.6f};
                    addWoundCarve(s, hd, "woundCheek", hc + onEllipsoid(dir, R), dir, 0.13f * hh * woundSize(51u),
                                  {1.f, 0.9f * vary(52u, 0.8f, 1.25f), 1.2f}, surfaceProbe, woundDepth(53u));
                    for (int row = 0; !anatomical && row < 2; ++row) { // upper + lower teeth rows on that side
                        std::vector<Vec3> pts;
                        const float y = row == 0 ? -0.30f : -0.33f; // at the lip line
                        for (int j = 0; j < 4; ++j) {
                            const float t = static_cast<float>(j) / 3.f;
                            pts.push_back(hc + Vec3{side * (0.04f + 0.15f * t), y, 0.33f - 0.2f * t * t} * hh);
                        }
                        addBoneChain(s, hd, row == 0 ? "teethUpper" : "teethLower", pts, 0.022f * hh);
                    }
                    ++made;
                    break;
                }
                [[fallthrough]];
            }
            case 3: { // limb stripped to the bone (forearm / front leg / hind leg)
                const char* cands[3][2] = {{"elbow", "wrist"}, {"elbow", "footF"}, {"knee", "footH"}};
                int a = -1, b = -1;
                for (auto& cnd : cands) {
                    a = find(std::string(cnd[0]) + otherS);
                    b = find(std::string(cnd[1]) + otherS);
                    if (a >= 0 && b >= 0) break;
                }
                if (a < 0 || b < 0) break;
                const Vec3 pa = s.worldPos(a), pb = s.worldPos(b);
                const float r = 0.85f * s.nodes[a].radius;
                Vec3 out{(otherS == "L" ? -1.f : 1.f), 0.f, 0.6f};
                if (anatomical) {
                    // The forearm may be raised or hanging. Probe across its
                    // actual axis, not along its length.
                    const Vec3 axis = fuhgl::math::normalize(pb - pa);
                    const Vec3 transverse = out - axis * fuhgl::math::dot(out, axis);
                    if (fuhgl::math::length(transverse) > 1e-4f) out = transverse;
                }
                for (int j = 0; j < 3; ++j) {
                    const float t = (0.25f + 0.25f * static_cast<float>(j)) +
                                    (anatomical ? 0.12f * (hash01(sd, 61u) - 0.5f) : 0.f);
                    const Vec3 on = pa + (pb - pa) * t + fuhgl::math::normalize(out) * r;
                    addWoundCarve(s, a, "woundLimb" + std::to_string(j), on, out, 1.05f * r * woundSize(62u + static_cast<unsigned>(j)),
                                  {1.f, 1.f, 1.f}, surfaceProbe, woundDepth(65u));
                }
                if (!anatomical) addBoneChain(s, a, "limbBone", {pa + (pb - pa) * 0.12f, pa + (pb - pa) * 0.88f}, 0.33f * s.nodes[a].radius);
                ++made;
                break;
            }
            case 4: { // chunk bitten out of the thigh
                int hp = find("hip" + sideS);
                int kn = find("knee" + sideS);
                if (hp < 0 || kn < 0) break;
                const Vec3 pa = s.worldPos(hp), pb = s.worldPos(kn);
                const float r = 0.85f * s.nodes[hp].radius;
                const Vec3 out{side * 0.6f, 0.f, 1.f};
                addWoundCarve(s, hp, "woundThigh", pa + (pb - pa) * (0.45f * vary(71u, 0.75f, 1.25f)) + fuhgl::math::normalize(out) * r, out,
                              0.8f * r * woundSize(72u), {1.f, 1.f, 1.f}, surfaceProbe, woundDepth(73u));
                if (!anatomical) addBoneChain(s, hp, "femur", {pa + (pb - pa) * 0.3f, pa + (pb - pa) * 0.6f}, 0.3f * s.nodes[hp].radius);
                ++made;
                break;
            }
            default: break;
        }
    }
}

} // namespace

void zombifySkeleton(Skeleton& skel, const ZombieParams& zp) {
    const int n = static_cast<int>(skel.nodes.size());
    if (n == 0) return;
    const float d = clamp01(zp.decay);
    const unsigned sd = zp.seed;
    const bool upright = skel.nodes[0].ellipsoid.y > skel.nodes[0].ellipsoid.z;
    const float sgn = zombieLimpLeft(sd) ? -1.f : 1.f; // tilt / limp / missing side
    const char limpSide = sgn < 0.f ? 'L' : 'R';
    const auto endsWith = [](const std::string& s, char c) { return !s.empty() && s.back() == c; };
    const auto startsWith = [](const std::string& s, const char* p) { return s.rfind(p, 0) == 0; };

    for (int i = 0; i < n; ++i) {
        SkeletonNode& nd = skel.nodes[i];
        // Bones retain their thickness. Wasting affects soft tissue in the anatomy
        // views as well as the lofted skin; the rig joints remain addressable.
        if (nd.layer == TissueLayer::Skeletal || nd.layer == TissueLayer::DeepBone) continue;
        if (nd.layer == TissueLayer::Fat) {
            nd.radius *= 1.f - 0.65f * d;
            continue;
        }
        if (nd.layer == TissueLayer::Muscle) {
            nd.radius *= 1.f - 0.22f * d;
            continue;
        }
        // emaciation: wasted limbs, sunken flanks
        switch (nd.part) {
            case BodyPart::LegUpper: case BodyPart::LegLower: case BodyPart::ArmUpper:
            case BodyPart::ArmLower: case BodyPart::Neck: case BodyPart::Tail:
                nd.radius *= 1.f - 0.18f * d;
                break;
            case BodyPart::Torso:
                nd.ellipsoid.x *= 1.f - 0.08f * d;
                break;
            default: break;
        }
        if (nd.name == "neck") {
            if (upright) { // slouch: the neck juts forward and sinks
                nd.offset.z += 0.45f * d * std::fabs(nd.offset.y);
                nd.offset.y *= 1.f - 0.12f * d;
            } else {       // quadrupeds: the head hangs low
                nd.offset.y -= 0.9f * d * nd.radius;
            }
        } else if (nd.name == "head") {
            nd.offset.x += sgn * 0.3f * d * nd.radius;  // tilted to one side
            nd.offset.y -= 0.25f * d * nd.radius;
            if (upright) nd.offset.z += 0.3f * d * nd.radius;
        } else if (nd.name == "jaw" || nd.name == "chin") {
            nd.offset.y -= 0.45f * d * nd.radius;        // gaping, slack jaw
        } else if (nd.part == BodyPart::LegLower && endsWith(nd.name, limpSide)) {
            nd.offset.x -= sgn * 0.12f * d * std::fabs(nd.offset.y); // knock-kneed limp leg
        } else if (startsWith(nd.name, "toe") && endsWith(nd.name, limpSide)) {
            nd.offset = fuhgl::math::fromAxisAngle(sgn * 0.6f * d, {0.f, 1.f, 0.f}) * nd.offset;
        }
    }
    // Loft geometry otherwise ignores the shrunken joint radii. Copy on write:
    // skeletons are copied for morph targets and the healthy original must stay intact.
    if (skel.loft && d > 0.f) {
        auto decayedLoft = std::make_shared<LoftSkin>(*skel.loft);
        for (auto& tube : decayedLoft->tubes)
            for (float& radius : tube.r) radius *= 1.f - 0.18f * d;
        for (auto& slice : decayedLoft->trunk) {
            slice.halfWidth *= 1.f - 0.08f * d;
            slice.halfDepth *= 1.f - 0.12f * d;
        }
        skel.loft = std::move(decayedLoft);
    }
    decayHumanFace(skel, zp);
    raiseZombieArms(skel, zp);
    // missing / broken parts (seeded, likelier with more decay)
    if (zp.missingParts && d > 0.f) {
        const auto shrink = [&](const std::string& name, float f) {
            std::vector<char> affected(static_cast<std::size_t>(n), 0);
            for (int i = 0; i < n; ++i) {
                SkeletonNode& nd = skel.nodes[i];
                const bool root = nd.name == name;
                const bool child = nd.parent >= 0 && affected[static_cast<std::size_t>(nd.parent)];
                if (!root && !child) continue;
                affected[static_cast<std::size_t>(i)] = 1;
                nd.radius *= f;
                if (child) nd.offset = nd.offset * f;
            }
        };
        const std::string other = sgn < 0.f ? "R" : "L";
        if (hash01(sd, 3u) < 0.8f * d) shrink("ear" + other, 0.12f);
        if (hash01(sd, 4u) < 0.55f * d) shrink("hand" + other, 0.15f);
        if (hash01(sd, 5u) < 0.7f * d)
            for (SkeletonNode& nd : skel.nodes)
                if (nd.name == "hornTip" + other) nd.offset = nd.offset * 0.35f;
        // tail: the last segments rotted away
        std::vector<int> tail;
        for (int i = 0; i < n; ++i)
            if (skel.nodes[i].part == BodyPart::Tail) tail.push_back(i);
        if (!tail.empty() && hash01(sd, 6u) < 0.85f * d) {
            const int lose = std::max(1, static_cast<int>(std::round(0.4f * d * tail.size())));
            for (int k = 0; k < lose && k < static_cast<int>(tail.size()) - 1; ++k) {
                SkeletonNode& nd = skel.nodes[tail[tail.size() - 1 - k]];
                nd.radius *= 0.08f;
                nd.offset = nd.offset * 0.2f;
            }
        }
    }
    skel.finalize();
    if (zp.decay > 0.f) {
        addBigWounds(skel, zp);
        skel.finalize();
    }
}

Anatomy zombifyAnatomy(const Anatomy& an, const Skeleton& skel, const ZombieParams& zp) {
    Anatomy z = an;
    const float d = clamp01(zp.decay);
    if (d <= 0.f) return an; // no decomposition of the flesh yet
    const float R = skel.nodes.empty() ? 0.3f : std::fmax(0.02f, skel.nodes[0].radius);
    z.woundDepth = 0.22f * R * d;
    z.woundFreq = 2.6f / R;
    z.woundCoverage = 0.14f * d; // small rot pits; the big wounds are carve nodes
    z.detailAmp = an.detailAmp * (1.f + 1.5f * d);
    z.fatThickness = an.fatThickness * (1.f - 0.8f * d);
    z.sagAmp = an.sagAmp * (1.f + 0.8f * d);
    z.seed = an.seed ^ (zp.seed * 0x9E3779B9u);
    return z;
}

Palette zombifyPalette(const Palette& pal, const ZombieParams& zp) {
    Palette z = pal;
    const float d = clamp01(zp.decay);
    if (d <= 0.f) return pal;
    const auto sicken = [d](const Vec3& c, float hue, float satMul, float valMul) {
        Hsv h = rgbToHsv(c);
        h.h = lerpHue(h.h, hue, 0.75f * d);
        h.s = clamp01(lerpF(h.s, h.s * satMul, d) + 0.08f * d);
        h.v = clamp01(h.v * lerpF(1.f, valMul, d));
        return hsvToRgb(h);
    };
    z.dorsal = sicken(pal.dorsal, 78.f, 0.4f, 0.8f);
    z.ventral = sicken(pal.ventral, 70.f, 0.45f, 0.8f);
    z.patternColor = sicken(pal.patternColor, 30.f, 0.6f, 0.6f);
    z.accent = fuhgl::math::lerp(pal.accent, Vec3{0.84f, 0.86f, 0.74f}, d); // milky eyes
    z.keratin = fuhgl::math::lerp(pal.keratin, Vec3{0.52f, 0.45f, 0.28f}, d);
    z.roughness = lerpF(pal.roughness, 0.72f, d);
    z.furDensity = pal.furDensity * (1.f - 0.6f * d); // fur falls out
    z.rot = std::fmax(pal.rot, d);
    z.blood = std::fmax(pal.blood, 0.8f * d);
    return z;
}

Gait zombifyGait(const Gait& g, const ZombieParams& zp) {
    Gait z = g;
    const float d = clamp01(zp.decay);
    z.cycleHz = g.cycleHz * (1.f - 0.45f * d);
    z.strideLength = g.strideLength * (1.f - 0.4f * d);
    z.liftHeight = g.liftHeight * (1.f - 0.7f * d);  // shuffling feet
    z.spineWaveAmp = g.spineWaveAmp * (1.f + 1.5f * d);
    z.breathAmp = 0.f;                               // the dead don't breathe
    z.armSwing = g.armSwing * (1.f - 0.85f * d);     // stiff, outstretched arms
    z.limp = std::fmax(g.limp, 0.6f * d);
    if (d > 0.f) z.limpLeft = zombieLimpLeft(zp.seed);
    return z;
}

} // namespace fuhglgraphics::procedural
