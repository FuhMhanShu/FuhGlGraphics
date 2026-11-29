// G32 extension: procedural humans (any sex and age) on the creature pipeline — growth
// curves + dimorphism + ageing -> skeleton graph -> layered anatomy SDF (shared with the
// animals) -> marching cubes -> UV-free per-vertex paint (skin, hair, eyes, clothing) ->
// walking gait; zombie mode via the shared zombify*() functions + zombifyLook().
// Pure CPU, deterministic per seed, no GL.

#include <fuhglgraphics/procedural/humangen.hpp>

#include <fuhglgraphics/procedural/noise.hpp>

#include "creature_internal.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace fuhglgraphics::procedural {

using fuhgl::math::Vec3;
using namespace detail;

namespace {

/// @brief Piecewise-linear lookup in an (x, y) table sorted by x (clamped at the ends).
float table(const std::vector<std::pair<float, float>>& t, float x) {
    if (x <= t.front().first) return t.front().second;
    for (std::size_t i = 1; i < t.size(); ++i)
        if (x <= t[i].first) {
            const float a = (x - t[i - 1].first) / (t[i].first - t[i - 1].first);
            return lerpF(t[i - 1].second, t[i].second, a);
        }
    return t.back().second;
}

/// @brief Median stature [m] by age and sex (WHO/CDC-like growth curve; the female growth
/// spurt comes ~2 years earlier, males end ~13 cm taller), minus age-related shrinking.
float statureAt(float age, Sex sex) {
    static const std::vector<std::pair<float, float>> child = {
        {0.f, 0.50f}, {0.5f, 0.67f}, {1.f, 0.75f}, {2.f, 0.87f}, {3.f, 0.95f}, {4.f, 1.02f},
        {5.f, 1.10f}, {6.f, 1.16f}, {8.f, 1.28f}, {10.f, 1.39f}};
    static const std::vector<std::pair<float, float>> female = {
        {10.f, 1.39f}, {11.f, 1.44f}, {12.f, 1.51f}, {13.f, 1.57f}, {14.f, 1.60f},
        {15.f, 1.62f}, {16.f, 1.63f}, {18.f, 1.64f}};
    static const std::vector<std::pair<float, float>> male = {
        {10.f, 1.39f}, {11.f, 1.43f}, {12.f, 1.49f}, {13.f, 1.56f}, {14.f, 1.64f},
        {15.f, 1.70f}, {16.f, 1.73f}, {17.f, 1.75f}, {18.f, 1.77f}};
    float h = age <= 10.f ? table(child, age) : table(sex == Sex::Female ? female : male, age);
    if (age > 40.f) h *= 1.f - 0.0008f * (std::fmin(age, 100.f) - 40.f); // vertebral shrinking
    return h;
}

/// @brief Absolute-position node builder (offsets are derived from the parent's position).
struct HumanBuilder {
    Skeleton s;
    std::vector<Vec3> abs;
    int add(const std::string& name, int parent, const Vec3& p, float r, const Vec3& ell,
            BodyPart part) {
        const Vec3 off = parent >= 0 ? p - abs[static_cast<std::size_t>(parent)] : p;
        abs.push_back(p);
        return s.addNode(name, parent, off, r, ell, part);
    }
};

} // namespace

// --- traits -> anthropometry ------------------------------------------------------------

HumanBlueprint deriveHumanBlueprint(const HumanTraits& t, unsigned seed) {
    HumanBlueprint bp;
    bp.seed = seed;
    bp.sex = t.sex;
    const float age = fuhgl::math::clamp(t.ageYears, 0.f, 100.f);
    bp.age = age;
    const bool male = t.sex == Sex::Male;
    const auto var = [seed](unsigned k, float amp) { return 1.f + amp * (2.f * hash01(seed, k) - 1.f); };

    bp.puberty = male ? fuhgl::math::smoothstep(11.f, 17.5f, age)
                      : fuhgl::math::smoothstep(9.5f, 15.5f, age);
    bp.elderly = fuhgl::math::smoothstep(50.f, 85.f, age);
    bp.babyFat = 1.f - fuhgl::math::smoothstep(0.5f, 6.f, age);
    const float grown = fuhgl::math::smoothstep(0.f, 12.f, age);
    const float P = bp.puberty;
    const float fat = clamp01(t.bodyFat);
    const float mus = clamp01(t.muscle);

    // stature + head/leg proportions (head 1/4 of the body at birth -> ~1/7.5 adult)
    const float H = statureAt(age, t.sex) * fuhgl::math::clamp(t.heightScale, 0.8f, 1.25f) * var(1u, 0.02f);
    bp.stature = H;
    const float headsPerBody =
        table({{0.f, 4.0f}, {1.f, 4.2f}, {3.f, 4.8f}, {6.f, 5.4f}, {10.f, 6.0f}, {15.f, 6.8f},
               {20.f, 7.3f}}, age) + (male ? 0.2f : 0.f) * P;
    bp.headHeight = H / headsPerBody;
    const float legFrac =
        table({{0.f, 0.32f}, {1.f, 0.35f}, {3.f, 0.41f}, {6.f, 0.45f}, {10.f, 0.48f}, {15.f, 0.50f}}, age) +
        (male ? 0.005f : -0.005f) * P;
    bp.legLength = legFrac * H * var(2u, 0.015f);
    bp.neckLength = lerpF(0.15f, 0.42f, grown) * bp.headHeight;
    bp.trunkLength = H - bp.legLength - bp.headHeight - bp.neckLength;

    // widths/depths (fractions of H): prepubertal sex-neutral -> adult dimorphic
    struct W { float sh, chW, chD, waW, waD, hiW, hiD; };
    const W kid{0.200f, 0.200f, 0.130f, 0.170f, 0.130f, 0.190f, 0.130f};
    const W fem{0.205f, 0.200f, 0.130f, 0.160f, 0.115f, 0.225f, 0.140f};
    const W mal{0.225f, 0.215f, 0.140f, 0.175f, 0.125f, 0.200f, 0.130f};
    const W& ad = male ? mal : fem;
    const float baby = 1.f + 0.35f * bp.babyFat;
    const float f0 = fat - 0.35f;
    const float spread = 0.08f * bp.elderly; // middle-age spread
    bp.shoulderWidth = lerpF(kid.sh, ad.sh, P) * H * (1.f + 0.06f * (mus - 0.5f) * (male ? P : 0.5f * P)) * var(3u, 0.03f);
    bp.chestWidth = lerpF(kid.chW, ad.chW, P) * H * baby * (1.f + 0.15f * f0);
    bp.chestDepth = lerpF(kid.chD, ad.chD, P) * H * baby * (1.f + 0.20f * f0);
    bp.waistWidth = lerpF(kid.waW, ad.waW, P) * H * baby * (1.f + 0.7f * f0 + spread) * var(4u, 0.03f);
    bp.waistDepth = lerpF(kid.waD, ad.waD, P) * H * baby * (1.f + 0.8f * f0 + spread);
    bp.hipWidth = lerpF(kid.hiW, ad.hiW, P) * H * baby * (1.f + 0.3f * f0) * var(5u, 0.03f);
    bp.hipDepth = lerpF(kid.hiD, ad.hiD, P) * H * baby * (1.f + 0.3f * f0);

    // limbs (babies have relatively short arms; feet relatively long)
    const float armFac = lerpF(0.85f, 1.f, grown);
    bp.upperArm = 0.186f * H * armFac;
    bp.forearm = 0.146f * H * armFac;
    bp.hand = 0.108f * H * lerpF(0.95f, 1.f, grown);
    bp.ankleHeight = lerpF(0.050f, 0.039f, grown) * H;
    const float kneeH = bp.ankleHeight + (bp.legLength - bp.ankleHeight) * 0.47f;
    bp.thigh = bp.legLength - kneeH;
    bp.shin = kneeH - bp.ankleHeight;
    bp.footLength = lerpF(0.165f, 0.152f, grown) * H;
    // limb radii: muscle, puberty (male arms/neck), infant chubbiness, ageing muscle loss
    const float limb = (0.9f + 0.2f * mus) * (1.f + 0.4f * bp.babyFat) * (1.f - 0.10f * bp.elderly);
    bp.upperArmR = lerpF(0.027f, male ? 0.031f : 0.027f, P) * H * limb * (1.f + 0.3f * f0);
    bp.forearmR = 0.020f * H * limb * (male ? 1.f + 0.06f * P : 1.f);
    bp.wristR = 0.015f * H * limb;
    bp.thighR = lerpF(0.050f, male ? 0.050f : 0.053f, P) * H * limb * (1.f + 0.4f * f0);
    bp.kneeR = 0.030f * H * limb;
    bp.ankleR = 0.019f * H * (1.f + 0.3f * bp.babyFat);
    bp.neckR = lerpF(0.030f, male ? 0.034f : 0.029f, P) * H * (1.f + 0.3f * bp.babyFat) * (1.f + 0.2f * f0);

    // dimorphic + ageing features
    bp.breast = male ? 0.f : P * clamp01(0.45f + 0.35f * hash01(seed, 6u) + 0.4f * f0);
    bp.bellyFat = clamp01(1.6f * (fat - 0.4f) + (male ? 0.35f : 0.2f) * bp.elderly);
    bp.browRidge = male ? 0.85f * P : 0.f;
    bp.jaw = 0.3f + (male ? 0.5f : 0.15f) * P;
    bp.kyphosis = bp.elderly * (0.55f + 0.45f * hash01(seed, 7u));
    // hair
    HairStyle hs = t.hair;
    if (hs == HairStyle::Auto) {
        if (male && hash01(seed, 8u) < 0.55f * bp.elderly) hs = HairStyle::Bald;
        else if (!male && age >= 2.5f) hs = HairStyle::Long;
        else hs = HairStyle::Short;
    }
    bp.hair = hs;
    bp.hairVolume = (0.3f + 0.7f * fuhgl::math::smoothstep(0.f, 3.f, age)) * (1.f - 0.3f * bp.elderly);
    return bp;
}

Skeleton buildHumanSkeleton(const HumanBlueprint& bp) {
    HumanBuilder b;
    const float H = bp.stature;
    const float hh = bp.headHeight;
    const float trunk = bp.trunkLength;
    const float yHip = bp.legLength;
    const float yShoulder = yHip + trunk;
    const float k = bp.kyphosis;
    const float grown = fuhgl::math::smoothstep(0.f, 12.f, bp.age);

    // trunk: chest (root, upright ellipsoid) -> waist -> pelvis; the stoop shifts the upper
    // body forward relative to the pelvis
    const float r0 = 0.5f * bp.chestDepth;
    const float yC = yHip + 0.68f * trunk;
    const int torso = b.add("torso", -1, {0.f, yC, 0.012f * H * k}, r0,
                            {0.5f * bp.chestWidth / r0, 0.34f * trunk / r0, 1.f}, BodyPart::Torso);
    const float rw = 0.5f * bp.waistDepth;
    const int waist = b.add("waist", torso, {0.f, yHip + 0.40f * trunk, 0.f}, rw,
                            {0.5f * bp.waistWidth / rw, 0.26f * trunk / rw, 1.f}, BodyPart::Torso);
    const float rp = 0.5f * bp.hipDepth;
    const int pelvis = b.add("pelvis", waist, {0.f, yHip + 0.12f * trunk, -0.006f * H}, rp,
                             {0.5f * bp.hipWidth / rp, 0.20f * trunk / rp, 1.f}, BodyPart::Torso);
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        b.add(sd == 0 ? "gluteL" : "gluteR", pelvis,
              {sx * 0.2f * bp.hipWidth, yHip + 0.06f * trunk, -0.006f * H - 0.22f * bp.hipDepth},
              0.30f * bp.hipDepth, {1.f, 1.1f, 1.f}, BodyPart::Torso);
    }
    if (bp.bellyFat > 0.05f) {
        b.add("belly", waist, {0.f, yHip + 0.34f * trunk, 0.12f * bp.waistDepth},
              0.5f * bp.waistDepth * (0.55f + 0.4f * bp.bellyFat), {1.2f, 1.f, 1.f}, BodyPart::Torso);
    }
    if (bp.breast > 0.05f) {
        const float br = H * (0.019f + 0.016f * bp.breast);
        for (int sd = 0; sd < 2; ++sd) {
            const float sx = sd == 0 ? -1.f : 1.f;
            b.add(sd == 0 ? "breastL" : "breastR", torso,
                  {sx * 0.21f * bp.chestWidth, yC - (0.04f + 0.04f * bp.breast * bp.elderly) * trunk,
                   0.012f * H * k + 0.5f * bp.chestDepth - 0.85f * br},
                  br, {1.f, 0.92f, 0.85f}, BodyPart::Torso);
        }
    }

    // neck + head (face toward +Z), forward stoop for the elderly
    const int neck = b.add("neck", torso, {0.f, yShoulder + 0.35f * bp.neckLength, (0.004f + 0.04f * k) * H},
                           bp.neckR, {1.f, 1.25f, 1.f}, BodyPart::Neck);
    const Vec3 hc{0.f, yShoulder + bp.neckLength + 0.5f * hh - 0.02f * H * k, (0.012f + 0.07f * k) * H};
    const float rh = 0.5f * hh;
    const Vec3 headEll{lerpF(0.86f, 0.72f, grown), 1.f, lerpF(0.98f, 0.86f, grown)};
    const Vec3 headR = headEll * rh;
    const int head = b.add("head", neck, hc, rh, headEll, BodyPart::Head);
    const auto at = [&](float x, float y, float z) { return hc + Vec3{x, y, z} * hh; };
    const float jawS = 0.8f + 0.4f * bp.jaw;
    b.add("chin", head, at(0.f, -0.32f, 0.24f * headEll.z / 0.86f), 0.15f * hh * jawS * lerpF(0.7f, 1.f, grown),
          {1.1f, 0.85f, 1.f}, BodyPart::Head);
    // jaw angles: wider, squarer lower face with a stronger jaw (male puberty)
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        b.add(sd == 0 ? "jawL" : "jawR", head, at(sx * (0.20f + 0.05f * bp.jaw), -0.24f, 0.06f),
              (0.10f + 0.04f * bp.jaw) * hh * lerpF(0.7f, 1.f, grown), {0.8f, 1.f, 1.2f}, BodyPart::Head);
    }
    b.add("nose", head, at(0.f, -0.06f, 0.43f * headEll.z / 0.86f), 0.06f * hh * lerpF(0.7f, 1.f, grown),
          {0.75f, 1.35f, 1.2f}, BodyPart::Head);
    if (bp.browRidge > 0.1f)
        b.add("browRidge", head, at(0.f, 0.10f, 0.36f), 0.06f * hh * (0.4f + 0.6f * bp.browRidge),
              {2.8f, 0.55f, 0.8f}, BodyPart::Head);
    // eyes sit in the face surface (front of the head ellipsoid), the ball protrudes slightly
    const float eyeR = lerpF(0.055f, 0.045f, grown) * hh;
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const float ex = 0.165f * hh, ey = 0.035f * hh;
        const float q = 1.f - (ex / headR.x) * (ex / headR.x) - (ey / headR.y) * (ey / headR.y);
        const float zs = headR.z * std::sqrt(std::fmax(0.f, q));
        b.add(sd == 0 ? "eyeL" : "eyeR", head, hc + Vec3{sx * ex, ey, zs - 0.55f * eyeR}, eyeR,
              {1.f, 1.f, 1.f}, BodyPart::Eye);
        b.add(sd == 0 ? "earL" : "earR", head, hc + Vec3{sx * (headR.x - 0.01f * hh), -0.02f * hh, -0.02f * hh},
              0.10f * hh, {0.38f, 1.25f, 0.75f}, BodyPart::Head);
    }
    // hair volume: a cap shifted up/back (covers skull top/back, leaves the face free);
    // long hair adds strands down the back to the shoulders
    if (bp.hair != HairStyle::Bald) {
        const float v = bp.hairVolume;
        const int cap = b.add("hair", head, hc + Vec3{0.f, 0.10f, -0.06f} * hh, rh,
                              Vec3{headEll.x * 1.08f, 0.88f, headEll.z * 1.07f} * (0.96f + 0.06f * v),
                              BodyPart::Hair);
        if (bp.hair == HairStyle::Long && v > 0.5f) {
            const int back = b.add("hairBack", cap, at(0.f, -0.50f, -0.30f), 0.2f * hh,
                                   {1.6f, 1.5f, 0.65f}, BodyPart::Hair);
            b.add("hairTip", back, at(0.f, -0.95f, -0.36f + 0.1f * k), 0.16f * hh,
                  {1.9f, 1.3f, 0.55f}, BodyPart::Hair);
        }
    }

    // arms: shoulder (ArmUpper) -> elbow (ArmLower) -> wrist + hand (Hand), slight A-pose
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const std::string suf = sd == 0 ? "L" : "R";
        const Vec3 sh{sx * 0.5f * bp.shoulderWidth, yShoulder - 0.035f * H, (0.004f + 0.025f * k) * H};
        // joint ellipsoids ~ the link capsule radius (0.85 r) so joints do not bulge like
        // an action figure's ball joints
        const int s1 = b.add("shoulder" + suf, torso, sh, 1.1f * bp.upperArmR, {0.92f, 0.92f, 0.92f},
                             BodyPart::ArmUpper);
        const Vec3 el = sh + Vec3{sx * 0.10f * bp.upperArm, -0.99f * bp.upperArm, -0.02f * bp.upperArm};
        const int s2 = b.add("elbow" + suf, s1, el, 0.75f * bp.upperArmR, {0.86f, 0.86f, 0.86f}, BodyPart::ArmLower);
        const Vec3 wr = el + Vec3{sx * 0.06f * bp.forearm, -0.98f * bp.forearm, 0.12f * bp.forearm};
        const int s3 = b.add("wrist" + suf, s2, wr, bp.wristR, {0.88f, 0.88f, 0.88f}, BodyPart::Hand);
        b.add("hand" + suf, s3, wr + Vec3{0.f, -0.55f * bp.hand, 0.03f * bp.hand}, 0.24f * bp.hand,
              {0.42f, 1.25f, 0.95f}, BodyPart::Hand);
    }

    // legs: hip (LegUpper) -> knee (LegLower) -> ankle (Foot) -> toe + heel
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const std::string suf = sd == 0 ? "L" : "R";
        const float hx = sx * 0.24f * bp.hipWidth;
        const Vec3 hip{hx, yHip, -0.004f * H};
        const int l1 = b.add("hip" + suf, pelvis, hip, bp.thighR, {1.f, 1.f, 1.f}, BodyPart::LegUpper);
        const Vec3 kn{hx * 0.8f, yHip - bp.thigh, 0.010f * H + 0.012f * H * bp.elderly};
        const int l2 = b.add("knee" + suf, l1, kn, bp.kneeR, {0.9f, 0.9f, 0.9f}, BodyPart::LegLower);
        const Vec3 an{hx * 0.8f, bp.ankleHeight, -0.004f * H};
        const int l3 = b.add("ankle" + suf, l2, an, bp.ankleR, {1.f, 1.f, 1.f}, BodyPart::Foot);
        const float toeR = 0.19f * bp.footLength;
        b.add("toe" + suf, l3, {an.x + sx * 0.01f * H, 0.55f * toeR, an.z + 0.55f * bp.footLength}, toeR,
              {1.f, 0.55f, 1.6f}, BodyPart::Foot);
        const float heelR = 0.16f * bp.footLength;
        b.add("heel" + suf, l3, {an.x, heelR, an.z - 0.12f * bp.footLength}, heelR, {0.9f, 1.f, 1.1f},
              BodyPart::Foot);
    }
    (void)torso;
    Skeleton s = std::move(b.s);
    s.finalize();
    return s;
}

Anatomy deriveHumanAnatomy(const HumanBlueprint& bp) {
    Anatomy an;
    const float H = bp.stature;
    an.seed = bp.seed;
    an.boneBlendK = 0.004f * H;
    an.muscleBlendK = 0.012f * H;
    an.skinBlendK = 0.026f * H;
    an.boneRadiusScale = 0.55f;
    an.sagAmp = 0.006f * H * (0.3f + bp.bellyFat + 0.5f * bp.elderly);
    an.sagHeight = 10.f * H;
    an.detailAmp = 0.00025f * H * (1.f + bp.elderly); // soft folds, a little more with age
    an.detailFreq = 25.f / H;
    an.detailOctaves = 2;
    an.scaleAmp = 0.f;                                        // no scales on humans
    an.scaleFreq = 30.f / H;
    an.fatThickness = 0.004f * H * clamp01(bp.bellyFat + 0.5f) + 0.006f * H * bp.babyFat;
    return an;
}

// --- look --------------------------------------------------------------------------------

HumanLook deriveHumanLook(const HumanTraits& t, unsigned seed) {
    HumanLook L;
    const float age = fuhgl::math::clamp(t.ageYears, 0.f, 100.f);
    const float elderly = fuhgl::math::smoothstep(50.f, 85.f, age);
    // skin: light..dark ramp (melanin), slightly paler/greyer with age
    const float st = clamp01(t.skinTone);
    const Vec3 skinRamp[4] = {{0.88f, 0.70f, 0.60f}, {0.85f, 0.64f, 0.50f}, {0.58f, 0.40f, 0.28f},
                              {0.30f, 0.19f, 0.13f}};
    const float sp = st * 3.f;
    const int si = std::min(2, static_cast<int>(sp));
    L.skin = fuhgl::math::lerp(skinRamp[si], skinRamp[si + 1], sp - si);
    L.skin = fuhgl::math::lerp(L.skin, Vec3{0.80f, 0.74f, 0.70f} * (L.skin.x + 0.1f), 0.15f * elderly);
    L.lips = fuhgl::math::lerp(L.skin, Vec3{0.66f, 0.30f, 0.32f} * (0.55f + 0.5f * L.skin.x), 0.55f);
    // hair: blond..brown..black, greying from ~40, white at ~80
    const float ht = clamp01(t.hairTone);
    const Vec3 hairRamp[3] = {{0.78f, 0.62f, 0.36f}, {0.32f, 0.20f, 0.11f}, {0.05f, 0.04f, 0.035f}};
    const int hi = ht < 0.5f ? 0 : 1;
    L.hair = fuhgl::math::lerp(hairRamp[hi], hairRamp[hi + 1], ht * 2.f - hi);
    const float grey = fuhgl::math::smoothstep(38.f, 80.f, age) * (0.7f + 0.3f * hash01(seed, 21u));
    L.hair = fuhgl::math::lerp(L.hair, Vec3{0.80f, 0.79f, 0.76f}, grey);
    L.hairDensity = age < 1.5f ? 0.45f + 0.35f * age / 1.5f : 1.f - 0.25f * elderly;
    // eyes: blue..green/hazel..brown
    const float et = clamp01(t.eyeTone);
    const Vec3 eyeRamp[3] = {{0.25f, 0.45f, 0.70f}, {0.35f, 0.45f, 0.22f}, {0.22f, 0.12f, 0.06f}};
    const int ei = et < 0.5f ? 0 : 1;
    L.iris = fuhgl::math::lerp(eyeRamp[ei], eyeRamp[ei + 1], et * 2.f - ei);
    // clothing by age, seeded colors
    const auto pick = [seed](unsigned k, const std::vector<Vec3>& c) {
        return c[static_cast<std::size_t>(hash01(seed, k) * c.size()) % c.size()];
    };
    if (age < 2.5f) {
        L.clothing = Clothing::Onesie;
        L.top = pick(22u, {{0.70f, 0.82f, 0.92f}, {0.95f, 0.78f, 0.82f}, {0.95f, 0.92f, 0.70f},
                           {0.78f, 0.90f, 0.76f}});
        L.bottom = L.top;
        L.shoes = L.top;
        L.longSleeves = true;
    } else if (age < 13.f) {
        L.clothing = Clothing::ShirtShorts;
        L.top = pick(22u, {{0.85f, 0.25f, 0.20f}, {0.20f, 0.50f, 0.80f}, {0.95f, 0.75f, 0.15f},
                           {0.30f, 0.65f, 0.35f}, {0.65f, 0.35f, 0.70f}});
        L.bottom = pick(23u, {{0.18f, 0.25f, 0.45f}, {0.45f, 0.40f, 0.30f}, {0.25f, 0.25f, 0.27f}});
        L.shoes = pick(24u, {{0.85f, 0.85f, 0.88f}, {0.20f, 0.35f, 0.70f}, {0.70f, 0.15f, 0.15f}});
    } else if (age < 65.f) {
        L.clothing = Clothing::ShirtTrousers;
        L.top = t.sex == Sex::Female
                    ? pick(22u, {{0.70f, 0.20f, 0.30f}, {0.90f, 0.88f, 0.84f}, {0.25f, 0.45f, 0.55f},
                                 {0.55f, 0.65f, 0.45f}})
                    : pick(22u, {{0.25f, 0.35f, 0.55f}, {0.85f, 0.85f, 0.82f}, {0.35f, 0.40f, 0.30f},
                                 {0.55f, 0.20f, 0.18f}});
        L.bottom = pick(23u, {{0.16f, 0.22f, 0.38f}, {0.20f, 0.20f, 0.22f}, {0.42f, 0.36f, 0.26f}});
        L.shoes = pick(24u, {{0.12f, 0.10f, 0.09f}, {0.35f, 0.22f, 0.12f}, {0.85f, 0.85f, 0.85f}});
        L.longSleeves = hash01(seed, 25u) < 0.5f;
    } else {
        L.clothing = Clothing::Cardigan;
        L.top = pick(22u, {{0.55f, 0.45f, 0.38f}, {0.45f, 0.50f, 0.58f}, {0.60f, 0.35f, 0.38f},
                           {0.45f, 0.50f, 0.38f}});
        L.bottom = pick(23u, {{0.30f, 0.30f, 0.32f}, {0.42f, 0.38f, 0.30f}, {0.22f, 0.24f, 0.32f}});
        L.shoes = pick(24u, {{0.20f, 0.14f, 0.10f}, {0.10f, 0.10f, 0.10f}});
        L.longSleeves = true;
    }
    L.roughness = 0.75f;
    return L;
}

HumanLook zombifyLook(const HumanLook& look, const ZombieParams& zp) {
    HumanLook z = look;
    const float d = clamp01(zp.decay);
    const auto sicken = [d](const Vec3& c, float hue, float satMul, float valMul, float minSat) {
        Hsv h = rgbToHsv(c);
        h.h = lerpHue(h.h, hue, 0.8f * d);
        h.s = clamp01(lerpF(h.s, std::fmax(minSat, h.s * satMul), d));
        h.v = clamp01(h.v * lerpF(1.f, valMul, d));
        return hsvToRgb(h);
    };
    z.skin = sicken(look.skin, 95.f, 0.4f, 0.72f, 0.16f);
    z.lips = fuhgl::math::lerp(look.lips, Vec3{0.24f, 0.17f, 0.21f}, d);
    z.iris = fuhgl::math::lerp(look.iris, Vec3{0.80f, 0.82f, 0.74f}, 0.4f + 0.6f * d); // milky
    z.sclera = fuhgl::math::lerp(look.sclera, Vec3{0.74f, 0.70f, 0.50f}, d);
    z.hair = sicken(look.hair, 40.f, 0.5f, 0.8f, 0.f);
    z.hairDensity = look.hairDensity * (1.f - 0.35f * d);
    // clothes keep their hue (still recognizable as clothing), just faded and grimy
    const auto fade = [d](const Vec3& c) {
        Hsv h = rgbToHsv(c);
        h.s *= 1.f - 0.4f * d;
        h.v *= 1.f - 0.3f * d;
        return hsvToRgb(h);
    };
    z.top = fade(look.top);
    z.bottom = fade(look.bottom);
    z.shoes = fade(look.shoes);
    z.rot = std::fmax(look.rot, d);
    z.blood = std::fmax(look.blood, 0.85f * d);
    z.dirt = std::fmax(look.dirt, 0.25f + 0.45f * d);
    z.torn = std::fmax(look.torn, 0.55f * d);
    z.roughness = lerpF(look.roughness, 0.7f, d);
    return z;
}

// --- per-vertex paint ----------------------------------------------------------------------

void paintHuman(SurfaceMasks& surf, const Skeleton& skel, const HumanBlueprint& bp,
                const HumanLook& look, const Anatomy& an) {
    if (!skel.finalized() || surf.mesh.vertexCount() == 0) return;
    enum Region { Skin, Top, Bottom, Shoes, HairR, EyeR, Ear };
    const int n = static_cast<int>(skel.nodes.size());
    // region per node from body part + clothing style
    std::vector<int> region(static_cast<std::size_t>(n), Skin);
    int headNode = -1;
    const Clothing cl = look.clothing;
    const bool sleeves = look.longSleeves || cl == Clothing::Onesie || cl == Clothing::Cardigan;
    for (int i = 0; i < n; ++i) {
        const SkeletonNode& nd = skel.nodes[i];
        const bool lowerTrunk = nd.name == "pelvis" || nd.name.rfind("glute", 0) == 0;
        int r = Skin;
        switch (nd.part) {
            case BodyPart::Torso: r = (lowerTrunk && cl != Clothing::Onesie) ? Bottom : Top; break;
            case BodyPart::ArmUpper: r = Top; break;
            case BodyPart::ArmLower: r = sleeves ? Top : Skin; break;
            case BodyPart::LegUpper: r = cl == Clothing::Onesie ? Top : Bottom; break;
            case BodyPart::LegLower: r = cl == Clothing::Onesie ? Top : (cl == Clothing::ShirtShorts ? Skin : Bottom); break;
            case BodyPart::Foot: r = cl == Clothing::Onesie ? Top : Shoes; break;
            case BodyPart::Hair: r = HairR; break;
            case BodyPart::Eye: r = EyeR; break;
            default: r = Skin; break;
        }
        if (nd.name == "earL" || nd.name == "earR") r = Ear;
        if (nd.name == "head") headNode = i;
        region[static_cast<std::size_t>(i)] = r;
    }
    const Vec3 hc = headNode >= 0 ? skel.worldPos(headNode) : Vec3{0.f, bp.stature, 0.f};
    const float hh = bp.headHeight;
    const float H = bp.stature;
    const Noise nz(an.seed ^ 0x51ED270Bu);
    const Noise wnz(an.seed); // the wound mask must match anatomySdf's noise
    const float hairBack = bp.hair == HairStyle::Long ? -2.f : -0.24f;
    const Vec3 dirtColor{0.24f, 0.20f, 0.15f};

    for (std::uint32_t vi = 0; vi < surf.mesh.vertexCount(); ++vi) {
        float* v = &surf.mesh.vertices[vi * 11];
        const Vec3 p{v[0], v[1], v[2]};
        const int np = nearestPrim(skel, p);
        if (np < 0) continue;
        const Skeleton::Prim& prim = skel.prims()[np];
        // a capsule is the segment of its parent node (e.g. the upper arm belongs to the
        // shoulder), an ellipsoid belongs to its own node
        const int node = prim.capsule ? skel.nodes[prim.node].parent : prim.node;
        int reg = region[static_cast<std::size_t>(std::max(0, node))];
        const Vec3 q = (p - hc) / hh; // head-local coordinates in head heights
        const float fine = nz.fbm3(p.x * 60.f / H, p.y * 60.f / H, p.z * 60.f / H, 2, Noise::Base::Simplex);
        const float coarse = nz.fbm3(p.x * 8.f / H + 4.f, p.y * 8.f / H, p.z * 8.f / H - 2.f, 3,
                                     Noise::Base::Simplex);
        Vec3 skin = look.skin * (0.95f + 0.08f * fine);
        // hairline in head space: high on the forehead, low at the back (long hair: none)
        float hairMix = 0.f;
        if (reg == HairR || reg == Skin) {
            if (bp.hair == HairStyle::Bald) {
                // horseshoe fringe around the back of the head
                const float band = fuhgl::math::smoothstep(-0.24f, -0.18f, q.y) *
                                   (1.f - fuhgl::math::smoothstep(0.0f, 0.06f, q.y));
                hairMix = band * (1.f - fuhgl::math::smoothstep(-0.05f, 0.1f, q.z)) *
                          (q.y > -0.6f && q.y < 0.6f ? 1.f : 0.f);
            } else {
                const float line = lerpF(hairBack, 0.20f, fuhgl::math::smoothstep(-0.15f, 0.25f, q.z));
                hairMix = fuhgl::math::smoothstep(line - 0.02f, line + 0.02f, q.y + 0.02f * fine);
                if (reg == Skin && (q.y < -0.75f || std::fabs(q.x) > 0.7f)) hairMix = 0.f; // body skin
                if (reg == HairR && skel.nodes[prim.node].name != "hair") hairMix = 1.f;  // long strands
            }
            hairMix *= look.hairDensity;
        }
        Vec3 col;
        switch (reg) {
            case EyeR: {
                const Vec3 e = skel.worldPos(prim.node);
                const Vec3 dv = fuhgl::math::normalize(p - e);
                const float fw = dv.z; // eyes look along +Z
                col = look.sclera;
                col = fuhgl::math::lerp(col, look.iris, fuhgl::math::smoothstep(0.72f, 0.78f, fw));
                col = fuhgl::math::lerp(col, Vec3{0.03f, 0.03f, 0.03f},
                                        fuhgl::math::smoothstep(0.93f, 0.95f, fw) * (1.f - 0.7f * look.rot));
                break;
            }
            case Top: case Bottom: case Shoes: {
                Vec3 c = reg == Top ? look.top : (reg == Bottom ? look.bottom : look.shoes);
                // kids' t-shirts: horizontal stripes; trousers: fine twill grain
                if (reg == Top && cl == Clothing::ShirtShorts)
                    c = fuhgl::math::lerp(c, Vec3{0.95f, 0.95f, 0.93f},
                                          0.7f * fuhgl::math::smoothstep(0.3f, 0.4f, std::sin(p.y * 75.f / H * kTwoPi * 0.1f)));
                if (reg == Shoes && p.y < 0.012f * H) c = Vec3{0.08f, 0.07f, 0.07f}; // sole
                col = c * (0.86f + 0.22f * coarse + 0.06f * fine);
                if (look.dirt > 0.f) {
                    const float dm = fuhgl::math::smoothstep(0.55f - 0.4f * look.dirt, 0.85f - 0.4f * look.dirt,
                                                             0.5f + 0.5f * coarse + 0.3f * (1.f - p.y / H));
                    col = fuhgl::math::lerp(col, dirtColor, 0.6f * dm);
                }
                // torn cloth: skin shows through the holes
                if (look.torn > 0.f) {
                    const float tn = 0.5f + 0.5f * nz.fbm3(p.x * 14.f / H - 9.f, p.y * 14.f / H, p.z * 14.f / H, 3,
                                                           Noise::Base::Simplex);
                    const float t0 = 0.78f - 0.25f * look.torn;
                    const float hole = fuhgl::math::smoothstep(t0, t0 + 0.02f, tn);
                    col = fuhgl::math::lerp(col, skin * 0.9f, hole);
                    col = col * (1.f - 0.5f * fuhgl::math::smoothstep(t0 - 0.03f, t0, tn) * (1.f - hole)); // frayed edge
                }
                break;
            }
            default: { // skin, ears, scalp/hair
                col = skin;
                if (reg == Skin) {
                    // lips, eyebrows, cheeks in the face
                    const float lipX = 1.f - fuhgl::math::smoothstep(0.07f, 0.11f, std::fabs(q.x));
                    const float lipY = fuhgl::math::smoothstep(-0.255f, -0.235f, q.y) *
                                       (1.f - fuhgl::math::smoothstep(-0.175f, -0.155f, q.y));
                    const float front = fuhgl::math::smoothstep(0.22f, 0.3f, q.z);
                    col = fuhgl::math::lerp(col, look.lips, lipX * lipY * front);
                    const float mouthLine = 1.f - fuhgl::math::smoothstep(0.0f, 0.008f, std::fabs(q.y + 0.205f));
                    col = col * (1.f - 0.5f * mouthLine * lipX * front);
                    const float bx = std::fabs(q.x);
                    const float brow = fuhgl::math::smoothstep(0.06f, 0.08f, bx) * (1.f - fuhgl::math::smoothstep(0.23f, 0.26f, bx)) *
                                       fuhgl::math::smoothstep(0.085f, 0.095f, q.y) * (1.f - fuhgl::math::smoothstep(0.115f, 0.125f, q.y)) * front;
                    col = fuhgl::math::lerp(col, look.hair * 0.8f, 0.85f * brow * (0.4f + 0.6f * clamp01(bp.age / 3.f)));
                    const float cheek = std::exp(-((bx - 0.2f) * (bx - 0.2f) + (q.y + 0.1f) * (q.y + 0.1f)) / 0.006f) *
                                        front * (0.3f + 0.5f * bp.babyFat);
                    col = col * Vec3{1.f, 1.f - 0.12f * cheek, 1.f - 0.10f * cheek};
                    // age spots on old skin
                    if (bp.elderly > 0.f) {
                        const float w = worley3(p * (40.f / H), an.seed ^ 0x77u);
                        col = col * (1.f - 0.25f * bp.elderly * (1.f - fuhgl::math::smoothstep(0.05f, 0.12f, w)));
                    }
                }
                col = fuhgl::math::lerp(col, look.hair * (0.85f + 0.3f * fine), hairMix);
                break;
            }
        }
        // zombie overlays on exposed skin + blood everywhere (mouth, hands, clothes)
        const bool skinLike = reg == Skin || reg == Ear || (reg == HairR && hairMix < 0.5f);
        if (look.rot > 0.f && skinLike) {
            const float r = 0.5f + 0.5f * coarse;
            const float t = 0.66f - 0.3f * look.rot;
            col = fuhgl::math::lerp(col, look.rotColor * (0.8f + 0.3f * fine),
                                    0.8f * fuhgl::math::smoothstep(t, t + 0.1f, r));
            // dark veins
            const float vein = 1.f - fuhgl::math::smoothstep(0.0f, 0.04f, std::fabs(nz.simplex3(p.x * 30.f / H, p.y * 30.f / H, p.z * 30.f / H)));
            col = col * (1.f - 0.35f * look.rot * vein);
        }
        const float wm = woundMask(an, p, wnz);
        if (wm > 0.f) {
            const float deep = fuhgl::math::smoothstep(0.55f, 0.95f, wm);
            col = fuhgl::math::lerp(col, fuhgl::math::lerp(look.woundColor, look.woundColor * 0.3f, deep),
                                    fuhgl::math::smoothstep(0.05f, 0.4f, wm));
        }
        if (look.blood > 0.f && reg != EyeR) {
            float boost = 0.15f;
            const bool mouth = std::fabs(q.x) < 0.25f && q.y < -0.12f && q.y > -0.9f && q.z > 0.0f;
            if (mouth) boost = 1.f;
            if (prim.part == BodyPart::Hand) boost = 0.9f;
            if (reg == Top && q.y < -0.5f && q.y > -2.6f && p.z > hc.z - 0.1f * H) boost = std::fmax(boost, 0.6f);
            // splatter + vertical drips (noise stretched along y)
            const float sp = 0.5f + 0.5f * nz.fbm3(p.x * 25.f / H, p.y * 25.f / H + 3.f, p.z * 25.f / H, 3,
                                                   Noise::Base::Simplex);
            const float drip = 0.5f + 0.5f * nz.fbm3(p.x * 45.f / H, p.y * 6.f / H, p.z * 45.f / H - 5.f, 2,
                                                     Noise::Base::Simplex);
            const float b = std::fmax(sp, mouth ? drip + 0.05f : 0.f);
            const float t = 0.8f - 0.3f * look.blood * boost;
            col = fuhgl::math::lerp(col, look.bloodColor * (0.85f + 0.3f * fine),
                                    0.9f * fuhgl::math::smoothstep(t, t + 0.04f, b));
        }
        v[6] *= clamp01(col.x);
        v[7] *= clamp01(col.y);
        v[8] *= clamp01(col.z);
    }
}

// --- gait ------------------------------------------------------------------------------------

Gait deriveHumanGait(const HumanBlueprint& bp) {
    Gait g;
    const float L = std::fmax(0.1f, bp.legLength);
    g.cycleHz = 0.9f * std::sqrt(0.82f / L) * (1.f - 0.2f * bp.elderly); // Froude similarity
    g.strideLength = 0.30f * L * (1.f - 0.35f * bp.elderly);
    g.liftHeight = 0.07f * L;
    g.spineWaveAmp = 0.006f * bp.stature;
    g.spineWaveLength = 2.f * bp.stature;
    g.breathAmp = 0.01f;
    g.breathHz = bp.age < 10.f ? 0.4f : 0.25f;
    g.armSwing = 0.32f * (1.f - 0.4f * bp.elderly);
    g.legPhases = {0.f, 0.5f};
    return g;
}

} // namespace fuhglgraphics::procedural
