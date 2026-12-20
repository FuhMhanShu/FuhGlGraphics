// G32 extension: procedural humans (any sex and age) on the creature pipeline — growth
// curves + dimorphism + ageing -> skeleton graph -> layered anatomy SDF (shared with the
// animals) -> marching cubes -> UV-free per-vertex paint (skin, hair, eyes, clothing) ->
// walking gait; zombie mode via the shared zombify*() functions + zombifyLook().
// Pure CPU, deterministic per seed, no GL.

#include <fuhglgraphics/procedural/humangen.hpp>

#include <fuhglgraphics/procedural/noise.hpp>

#include "creature_internal.hpp"
#include "human_appearance_internal.hpp"

#include <algorithm>
#include <functional>
#include <memory>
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
    // sex-specific values: `sexv(male, female)` is the average of the two plus/minus half their
    // difference, scaled by the dimorphism trait (1 = the two given values, 0 = their mean)
    const float D = fuhgl::math::clamp(t.dimorphism, 0.f, 1.5f);
    const float sg = male ? 1.f : -1.f;
    const auto sexv = [D, sg, male](float m, float f) {
        return D == 1.f ? (male ? m : f) : 0.5f * (m + f) + sg * 0.5f * (m - f) * D;
    };
    bp.dimorphism = D;
    // body build: frame size (-1 slight .. 1 broad) and fat distribution (central <-> peripheral)
    const float fs = (clamp01(t.frame) - 0.5f) * 2.f;
    const float fd = fuhgl::math::clamp(t.fatDistribution, -1.f, 1.f);
    const float cen = 1.f - 0.6f * fd, per = 1.f + 0.6f * fd; // weights of central / peripheral fat
    bp.frame = clamp01(t.frame);
    bp.fatDistribution = fd;

    bp.puberty = male ? fuhgl::math::smoothstep(11.f, 17.5f, age)
                      : fuhgl::math::smoothstep(9.5f, 15.5f, age);
    bp.elderly = fuhgl::math::smoothstep(50.f, 85.f, age);
    bp.babyFat = 1.f - fuhgl::math::smoothstep(0.5f, 6.f, age);
    const float grown = fuhgl::math::smoothstep(0.f, 12.f, age);
    const float P = bp.puberty;
    const float fat = clamp01(t.bodyFat);
    const float mus = clamp01(t.muscle);

    // stature + head/leg proportions (head 1/4 of the body at birth -> 1/8 adult, body
    // measurement sheet "Koerper_Bauanleitung": man 1.795 / 0.225, woman 1.675 / 0.21)
    const float H = statureAt(age, t.sex) * fuhgl::math::clamp(t.heightScale, 0.8f, 1.25f) * var(1u, 0.02f);
    bp.stature = H;
    const float headsPerBody =
        table({{0.f, 4.0f}, {1.f, 4.2f}, {3.f, 4.8f}, {6.f, 5.4f}, {10.f, 6.0f}, {15.f, 6.8f},
               {20.f, 7.95f}}, age);
    // individual spread around the reference proportions (sheet = the average): head size,
    // leg length, neck length and arm length differ a little from person to person, so a crowd
    // is not made of one body at different heights
    bp.headHeight = H / headsPerBody * var(10u, 0.035f);
    const float legFrac =
        table({{0.f, 0.32f}, {1.f, 0.35f}, {3.f, 0.41f}, {6.f, 0.45f}, {10.f, 0.49f}, {15.f, 0.52f}}, age) +
        sexv(0.005f, -0.005f) * P;
    bp.legLength = legFrac * H * var(2u, 0.03f);
    bp.neckLength = lerpF(0.15f, 0.42f, grown) * bp.headHeight * var(11u, 0.15f);
    bp.trunkLength = H - bp.legLength - bp.headHeight - bp.neckLength;

    // widths/depths (fractions of H): prepubertal sex-neutral -> adult dimorphic
    struct W { float sh, chW, chD, waW, waD, hiW, hiD; };
    const W kid{0.200f, 0.200f, 0.130f, 0.170f, 0.130f, 0.190f, 0.130f};
    // (waists from the measurement sheet: man 0.151 x 0.104 H, woman 0.134 x 0.096 H)
    const W fem{0.190f, 0.182f, 0.117f, 0.115f, 0.099f, 0.245f, 0.140f};
    const W mal{0.212f, 0.215f, 0.135f, 0.144f, 0.118f, 0.200f, 0.130f};
    const W ad{sexv(mal.sh, fem.sh),   sexv(mal.chW, fem.chW), sexv(mal.chD, fem.chD), sexv(mal.waW, fem.waW),
               sexv(mal.waD, fem.waD), sexv(mal.hiW, fem.hiW), sexv(mal.hiD, fem.hiD)};
    const float baby = 1.f + 0.35f * bp.babyFat;
    const float f0 = fat - 0.35f;
    const float spread = 0.08f * bp.elderly; // middle-age spread
    // children store fat evenly (round trunk AND plump limbs), not as an adult belly/hip belt:
    // central weights shrink and limb weights grow with kidK (1 = toddler, 0 = teen)
    const float kidK = 1.f - fuhgl::math::smoothstep(3.f, 14.f, age);
    bp.shoulderWidth = lerpF(kid.sh, ad.sh, P) * H * (1.f + 0.10f * (mus - 0.5f) * sexv(1.f, 0.5f) * P) * (1.f + 0.10f * fs) * var(3u, 0.03f);
    bp.chestWidth = lerpF(kid.chW, ad.chW, P) * H * baby * (1.f + 0.15f * f0 * cen) * (1.f + 0.08f * fs) *
                    (1.f + 0.12f * (mus - 0.5f) * sexv(1.f, 0.5f) * P);
    bp.chestDepth = lerpF(kid.chD, ad.chD, P) * H * baby * (1.f + 0.20f * f0 * cen) * (1.f + 0.04f * fs);
    bp.waistWidth = lerpF(kid.waW, ad.waW, P) * H * baby * (1.f + 0.7f * (1.f - 0.5f * kidK) * f0 * cen + spread) * (1.f + 0.05f * fs) * var(4u, 0.03f);
    bp.waistDepth = lerpF(kid.waD, ad.waD, P) * H * baby * (1.f + 0.8f * (1.f - 0.5f * kidK) * f0 * cen + spread);
    bp.hipWidth = lerpF(kid.hiW, ad.hiW, P) * H * baby * (1.f + 0.3f * (1.f - 0.3f * kidK) * f0 * per) * (1.f + 0.09f * fs) * var(5u, 0.03f);
    bp.hipDepth = lerpF(kid.hiD, ad.hiD, P) * H * baby * (1.f + 0.3f * f0 * per);

    // limbs (babies have relatively short arms; feet relatively long)
    const float armFac = lerpF(0.85f, 1.f, grown) * var(12u, 0.03f);
    bp.upperArm = 0.168f * H * armFac; // measurement sheet: shoulder-elbow 0.167 H
    bp.forearm = 0.146f * H * armFac;
    bp.hand = 0.108f * H * lerpF(0.95f, 1.f, grown) * (1.f + sexv(0.035f, -0.045f) * P) * (1.f + 0.03f * fs) * var(13u, 0.04f); // larger male hands
    bp.ankleHeight = lerpF(0.050f, 0.047f, grown) * H; // sheet: ankle joint 0.047 H
    const float kneeH = bp.ankleHeight + (bp.legLength - bp.ankleHeight) * 0.5f; // sheet: knee 0.281 H
    bp.thigh = bp.legLength - kneeH;
    bp.shin = kneeH - bp.ankleHeight;
    bp.footLength = lerpF(0.165f, 0.152f, grown) * H * (1.f + sexv(0.035f, -0.05f) * P) * (1.f + 0.03f * fs); // larger male feet
    // limb radii: muscle, puberty (male arms/neck), infant chubbiness, ageing muscle loss
    const float limb = (0.85f + 0.3f * mus) * (1.f + 0.4f * bp.babyFat) * (1.f - 0.10f * bp.elderly);
    bp.upperArmR = lerpF(0.027f, sexv(0.031f, 0.027f), P) * H * limb * (1.f + 0.3f * (1.f + 0.8f * kidK) * f0 * (0.5f + 0.5f * per)) * (1.f + 0.05f * fs);
    bp.forearmR = 0.020f * H * limb * (1.f + sexv(0.06f, 0.f) * P) * (1.f + 0.04f * fs) * (1.f + 0.15f * f0 * (1.f + kidK));
    bp.wristR = 0.015f * H * limb * (1.f + 0.12f * fs);
    bp.thighR = lerpF(0.050f, sexv(0.050f, 0.053f), P) * H * limb * (1.f + 0.4f * (1.f + 0.8f * kidK) * f0 * per) * (1.f + 0.05f * fs);
    bp.kneeR = 0.030f * H * limb * (1.f + 0.06f * fs) * (1.f + 0.12f * f0 * (1.f + kidK));
    bp.ankleR = 0.019f * H * (1.f + 0.3f * bp.babyFat) * (1.f + 0.10f * fs);
    bp.neckR = lerpF(0.031f, sexv(0.035f, 0.031f), P) * H * (1.f + 0.3f * bp.babyFat) * (1.f + 0.2f * f0 * cen) * (1.f + 0.06f * fs) * (1.f + 0.2f * (mus - 0.5f));

    // dimorphic + ageing features
    // breasts: automatic (adult females, grows with body fat and the dimorphism trait) or the
    // breastSize override for any sex
    bp.breast = t.breastSize >= 0.f ? P * clamp01(t.breastSize)
                                    : (male ? 0.f : P * clamp01((0.4f + 0.35f * hash01(seed, 6u) + 0.9f * f0) * D));
    bp.bellyFat = clamp01(1.6f * (1.f - 0.5f * kidK) * (fat - 0.4f) * cen + (male ? 0.35f : 0.2f) * bp.elderly);
    bp.browRidge = clamp01(sexv(0.85f, 0.f) * P);
    // Individual jaw shape is independent of stature and stable across age morphs.
    bp.jaw = clamp01(0.3f + sexv(0.5f, 0.15f) * P +
                     (hash01(seed, 101u) - 0.5f) * 0.24f);
    // face shape: slider + seeded individual spread (triangular, +-0.7 * faceVariation), weaker in
    // children whose faces are still round and similar
    {
        const float fv = std::fmin(3.f, std::fmax(0.f, t.faceVariation));
        const float ageW = lerpF(0.5f, 1.f, fuhgl::math::smoothstep(0.f, 12.f, age));
        unsigned key = 200u;
        const auto eff = [&](float user) {
            ++key;
            const float sp = (hash01(seed, key) + hash01(seed, key + 50u) - 1.f) * 0.7f;
            return std::fmin(1.5f, std::fmax(-1.5f, (std::fmin(1.f, std::fmax(-1.f, user)) + fv * sp) * ageW));
        };
        const HumanFace& u = t.face;
        bp.face.width = eff(u.width);           bp.face.length = eff(u.length);
        bp.face.jaw = eff(u.jaw);               bp.face.chin = eff(u.chin);
        bp.face.chinWidth = eff(u.chinWidth);   bp.face.cheekbones = eff(u.cheekbones);
        bp.face.eyeSize = eff(u.eyeSize);       bp.face.eyeSpacing = eff(u.eyeSpacing);
        bp.face.eyeOpening = eff(u.eyeOpening); bp.face.browHeight = eff(u.browHeight);
        bp.face.noseLength = eff(u.noseLength); bp.face.noseWidth = eff(u.noseWidth);
        bp.face.noseBridge = eff(u.noseBridge); bp.face.lipFullness = eff(u.lipFullness);
        bp.face.mouthWidth = eff(u.mouthWidth); bp.face.earSize = eff(u.earSize);
    }
    bp.kyphosis = bp.elderly * (0.55f + 0.45f * hash01(seed, 7u));
    // hair
    HairStyle hs = t.hair;
    if (hs == HairStyle::Auto) {
        if (male && hash01(seed, 8u) < 0.55f * bp.elderly) hs = HairStyle::Bald;
        else if (!male && age >= 2.5f) hs = HairStyle::Long;
        else hs = HairStyle::Short;
    }
    bp.hair = hs;
    bp.hairLength = t.hairLength < 0.f ? -1.f
                    : (hs == HairStyle::Long ? std::fmin(0.7f, std::fmax(0.08f, t.hairLength))
                                             : std::fmin(0.14f, std::fmax(0.01f, t.hairLength)));
    bp.hairCurl = t.hairCurl < 0.f ? -1.f : clamp01(t.hairCurl);
    // facial hair (adult males): clean-shaven / stubble / full beard, seeded
    if (male && age >= 17.f) {
        const float r = hash01(seed, 9u);
        bp.facialHair = r < 0.4f ? 0.f : (r < 0.75f ? 0.4f : 1.f);
    }
    bp.hairVolume = (0.3f + 0.7f * fuhgl::math::smoothstep(0.f, 3.f, age)) * (1.f - 0.3f * bp.elderly);
    bp.muscle = mus * (1.f - 0.35f * bp.elderly);
    bp.fat = fat;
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
    // spine joints at the measurement sheet ratios (chest 0.716, waist 0.348, pelvis 0.036 of the
    // trunk above the hip joints - the same for man and woman)
    const float yC = yHip + 0.716f * trunk;
    const int torso = b.add("torso", -1, {0.f, yC, 0.012f * H * k}, r0,
                            {0.5f * bp.chestWidth / r0, 0.34f * trunk / r0, 1.f}, BodyPart::Torso);
    const float rw = 0.5f * bp.waistDepth;
    const int waist = b.add("waist", torso, {0.f, yHip + 0.348f * trunk, 0.f}, rw,
                            {0.5f * bp.waistWidth / rw, 0.26f * trunk / rw, 1.f}, BodyPart::Torso);
    const float rp = 0.5f * bp.hipDepth;
    const int pelvis = b.add("pelvis", waist, {0.f, yHip + 0.036f * trunk, -0.003f * H}, rp,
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
    // (neck and head over the spine: sheet neck joint z -0.012 m, head centre z 0)
    const int neck = b.add("neck", torso, {0.f, yShoulder + 0.275f * bp.neckLength, (-0.007f + 0.04f * k) * H},
                           bp.neckR, {1.f, 1.25f, 1.f}, BodyPart::Neck);
    const Vec3 hc{0.f, yShoulder + bp.neckLength + 0.5f * hh - 0.02f * H * k, (0.001f + 0.07f * k) * H};
    const float rh = 0.5f * hh;
    // adult skull: breadth ~0.66, length ~0.92 head heights (a narrower, longer skull than a
    // ball; children keep the rounder shape)
    const Vec3 headEll{lerpF(0.86f, 0.62f, grown), 1.f, lerpF(0.98f, 0.78f, grown)}; // reference heads
    const Vec3 headR = headEll * rh;
    // the skull ellipsoid stops short of the chin (y 0.86): jaw angles, mandible line and
    // chin shape the lower face (a full-height ellipsoid rounds it into a ball); features
    // still use the full-height ellipsoid `headR` as their depth guess
    const int head = b.add("head", neck, hc + Vec3{0.f, 0.07f, -0.04f} * hh, rh,
                           Vec3{headEll.x, 0.8f, headEll.z}, BodyPart::Head);
    // no neck->head link capsule: it tapered from the neck radius up to the head radius and
    // turned chin and neck into one cone. The neck column instead ends at the skull base
    // behind the jaw, so the jaw line and the hollow under the chin stay visible.
    b.s.nodes[static_cast<std::size_t>(head)].linkToParent = false;
    b.add("neckTop", neck, hc + Vec3{0.f, -0.31f, -0.1f} * hh, 1.02f * bp.neckR, {1.f, 1.f, 1.f}, BodyPart::Neck);
    // the face frame is pitched up a little (chin forward, forehead back): with an upright
    // frame the face read as looking down at the floor
    const float tilt = 0.12f;
    const float ct = std::cos(tilt), st = std::sin(tilt);
    const auto at = [&, ct, st](float x, float y, float z) {
        return hc + Vec3{x, y * ct + z * st, -y * st + z * ct} * hh;
    };
    // --- face (head-local units of head heights; +Z = forward) -------------------------
    // surface depth of the head ellipsoid in front, so features follow any head shape
    const Vec3 hr = headR / hh;
    const auto ellZ = [&](float x, float y) {
        const float q = 1.f - (x / hr.x) * (x / hr.x) - (y / hr.y) * (y / hr.y);
        return hr.z * std::sqrt(std::fmax(0.05f, q));
    };
    std::function<float(float, float)> surfZ = ellZ; // replaced by the measured face below
    const bool male = bp.sex == Sex::Male;
    const float P = bp.puberty;
    const float g = grown;
    // sexual dimorphism weights (adult averages): ma = male, fe = female, 0 before puberty
    const float Pd = P * bp.dimorphism;
    const float ma = male ? Pd : 0.f, fe = male ? 0.f : Pd;
    const float sgn = male ? 1.f : -1.f, Dm = bp.dimorphism;
    // feature: an unlinked surface feature (united after the carving); carve: subtracted
    const auto feat = [&](const std::string& nm, int par, float x, float y, float z, float r, const Vec3& ell) {
        const int i = b.add(nm, par, at(x, y, z), r * hh, ell, BodyPart::Head);
        b.s.nodes[static_cast<std::size_t>(i)].linkToParent = false;
        return i;
    };
    const auto carve = [&](const std::string& nm, int par, float x, float y, float z, float r, const Vec3& ell) {
        const int i = b.add(nm, par, at(x, y, z), r * hh, ell, BodyPart::Head);
        b.s.nodes[static_cast<std::size_t>(i)].carve = true;
        return i;
    };
    const float jawS = 0.8f + 0.4f * bp.jaw;
    // vertical face layout in head heights (vertex +0.5 .. chin -0.5): eyes at the middle,
    // nose base ~1/3 and mouth line ~1/2 of the way from the eyes to the chin; children
    // have a shorter lower face
    // measured on photos of adults (hairline .. chin = 0 .. 1: brows 0.31, eyes 0.40, nose
    // base 0.65, mouth line 0.75 -> head heights: brows +0.07, eyes 0.0, nose base -0.21,
    // mouth line -0.30)
    // (+ a frontal proportion sheet, weighted 60 % photos / 40 % sheet: brows +0.084, eyes
    // +0.008, nose base -0.197, mouth line -0.307; interpupillary 0.29, mouth width 0.24)
    // proportion sheet (the reference ideal, hairline..chin = 0..1): brows 0.255, eyes 0.35,
    // nose base 0.60, mouth line 0.754 -> head heights +0.111, +0.033, -0.172, -0.298;
    // interpupillary 0.30, mouth width 0.25, nose width 0.16
    const float yTip = lerpF(-0.115f, -0.145f, g), yAla = lerpF(-0.135f, -0.168f, g);
    const float yNostril = lerpF(-0.15f, -0.18f, g);
    const HumanFace& fc = bp.face; // effective face sliders (+ seeded variation)
    const float yLipU = lerpF(-0.215f, -0.277f, g) - 0.012f * fc.length, yLipL = lerpF(-0.255f, -0.319f, g) - 0.012f * fc.length; // closed mouth line -0.298
    const float yChin = lerpF(-0.37f, -0.40f, g) - 0.035f * fc.length;
    const float jawE = bp.jaw + 0.4f * fc.jaw;
    // eye line: half the head height (top..chin) like the reference heads
    const float eyeLine = lerpF(-0.045f, -0.057f, g);
    // cranium: the brain case, kept low and wide (a high, narrow dome reads as an egg)
    b.add("cranium", head, hc + Vec3{0.f, 0.14f, -0.08f} * hh, 0.37f * hh, Vec3{0.78f, 0.82f, 0.95f} * lerpF(1.04f, 1.f, g), // full crown at the back
          BodyPart::Head);
    // face mass: the soft-tissue volume of the face (brows to chin, cheekbone width ~0.6 head
    // heights, rounded forward). It replaces the full-radius sphere the old head->child link
    // capsules put into every head (ball / egg shape, crease lines on the cheeks).
    // (it ends above the jaw line: the jaw, chin and the set-back neck shape the underside)
    b.add("faceMass", head, at(0.f, -0.06f, 0.03f), 0.4f * hh,
          Vec3{lerpF(0.85f, 0.78f, g) * (1.f - 0.05f * fe) *
               lerpF(0.94f, 1.06f, hash01(bp.seed, 108u)) * (1.f + 0.14f * fc.width), 0.78f, 0.95f}, BodyPart::Head); // narrower, tapered female face
    // back of the skull (occiput) and flat temples/forehead plane
    b.add("occiput", head, at(0.f, -0.04f, -0.17f - sgn * 0.02f * Dm), 0.3f * hh, Vec3{0.86f, 0.85f, 0.8f}, BodyPart::Head);
    // male forehead slopes back from the brow ridge, female one is vertical and rounded
    b.add("forehead", head, at(0.f, 0.17f + 0.01f * fe, 0.08f - 0.022f * ma + 0.012f * fe), 0.27f * hh,
          Vec3{1.f, 0.72f, 0.62f + 0.08f * fe}, BodyPart::Head);
    // maxilla / dental arch: the narrow volume behind the lips (the skull no longer reaches
    // down there, so the lower face tapers from the cheekbones to the chin)
    b.add("maxilla", head, at(0.f, -0.245f, ellZ(0.f, -0.245f) - 0.1f), 0.13f * hh, Vec3{1.05f, 0.85f, 0.8f},
          BodyPart::Head);
    // A real jaw hinge at the midpoint between the mandibular condyles.
    // Keep the rest surface unchanged; the lower face and tissue descend
    // from this geometry-free rig joint.
    const int jaw = bp.anatomical ? b.add("jawHinge", head, at(0.f, -0.06f, -0.06f),
                                          0.012f * hh, {1.f, 1.f, 1.f}, BodyPart::Head) : head;
    if (jaw != head) {
        b.s.nodes[jaw].noGeometry = true;
        b.s.nodes[jaw].linkToParent = false;
    }
    // chin projection: the pogonion lies ~ in the plane of the lower lip (a chin 0.075 head
    // heights behind it read as a receding, beak-like profile); seeded +-0.03 individual spread,
    // women slightly less pronounced
    const float chinFwd = (0.07f - 0.01f * fe) + 0.03f * (2.f * hash01(bp.seed, 110u) - 1.f) + 0.04f * fc.chin;
    const int chin = b.add("chin", jaw, at(0.f, yChin, ellZ(0.f, yChin) - 0.03f + chinFwd), // projecting chin (reference profile)
                           0.095f * hh * jawS * lerpF(0.8f, 1.f, g) * (1.f + 0.12f * fc.chin), {1.15f + 0.25f * ma - 0.12f * fe + 0.3f * fc.chinWidth, 0.85f + 0.05f * ma, 0.9f}, BodyPart::Head); // broad square male / small rounded female chin
    if (jaw != head) {
        b.s.nodes[chin].linkToParent = false;
        b.s.nodes[chin].structural = true;
        b.s.nodes[chin].skinJoint = jaw;
    }
    // jaw angles (gonion) + mandible line: a wide, square lower face instead of a taper
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        // unlinked: a head->jaw link capsule left a visible crease from temple to jaw angle
        const int jw = b.add(sd == 0 ? "jawL" : "jawR", jaw, at(sx * (0.13f + sgn * 0.01f * Dm + 0.03f * jawE), -0.31f - 0.02f * ma + 0.02f * fe - 0.025f * fc.length, 0.02f + 0.01f * fe), // gonion below the ear lobe
                             (0.064f + 0.022f * jawE) * hh * lerpF(0.7f, 1.f, g), {0.82f, 1.f, 1.15f}, BodyPart::Head);
        b.s.nodes[static_cast<std::size_t>(jw)].linkToParent = false;
        if (jaw != head) b.s.nodes[jw].skinJoint = jaw;
        const int jl = b.add(sd == 0 ? "jawLineL" : "jawLineR", jaw,
                             at(sx * (0.1015f + sgn * 0.0135f * Dm + 0.02f * jawE), yChin + 0.05f, ellZ(0.105f, yChin + 0.05f) - 0.075f + 0.5f * chinFwd),
                             0.068f * hh * jawS * lerpF(0.8f, 1.f, g), {0.9f, 0.8f, 1.1f}, BodyPart::Head);
        b.s.nodes[static_cast<std::size_t>(jl)].linkToParent = false;
        if (jaw != head) b.s.nodes[jl].skinJoint = jaw;
        // cheekbones (zygomatic arch): width at the eye line
        const int zy = b.add(sd == 0 ? "zygoL" : "zygoR", head, at(sx * (0.235f + 0.02f * fc.cheekbones) * (1.f + 0.12f * fc.width), eyeLine - 0.03f, 0.03f), 0.065f * hh * (1.f + 0.25f * fc.cheekbones), // lateral of the eye: below it read as eye bags
                             {1.f, 0.7f, 1.f}, BodyPart::Head);
        b.s.nodes[static_cast<std::size_t>(zy)].linkToParent = false;
    }
    // children of the head never link to it: a link capsule starts at the head center with the
    // FULL head radius, i.e. every linked child put a sphere of 0.5 head heights into the skull
    // (the ball / egg shape whatever the skull ellipsoid; its rim crossed the cheeks as a line)
    for (SkeletonNode& nd : b.s.nodes)
        if (nd.parent == head && nd.linkToParent && !nd.carve) {
            nd.linkToParent = false;
            nd.structural = true; // still a body volume (carved by the sockets), not an overlay
        }
    // measure the real face surface (skull + jaw + fat after blending) by ray marching the
    // anatomy SDF from the front, so every feature sits exactly on/in the visible skin
    // instead of an analytic ellipsoid the blending has already inflated
    Skeleton probe = b.s;
    for (std::size_t i = 0; i < probe.nodes.size(); ++i) { // same head blend as the final skeleton
        int a = static_cast<int>(i);
        while (a >= 0 && a != head) a = probe.nodes[static_cast<std::size_t>(a)].parent;
        if (a != head) continue;
        // same blend radii as the final head (below): the softer lower face sits further out
        const std::string& pn = probe.nodes[i].name;
        const bool lower = pn == "chin" || pn == "jawL" || pn == "jawR" || pn == "jawLineL" || pn == "jawLineR" ||
                           pn == "maxilla" || pn == "faceMass" || pn == "head";
        probe.nodes[i].blend = lower ? 1.15f : 0.72f;
    }
    probe.finalize();
    const Anatomy probeAn = deriveHumanAnatomy(bp);
    surfZ = [&probe, &probeAn, &at, &ellZ](float x, float y) {
        float zo = ellZ(x, y) + 0.25f, zi = 0.f;
        if (anatomySdf(probe, probeAn, at(x, y, zi)) > 0.f) return ellZ(x, y);
        float z = zo;
        while (z > zi && anatomySdf(probe, probeAn, at(x, y, z)) > 0.f) z -= 0.01f;
        zo = z + 0.01f;
        zi = z;
        for (int it = 0; it < 14; ++it) {
            const float zm = 0.5f * (zo + zi);
            if (anatomySdf(probe, probeAn, at(x, y, zm)) > 0.f) zo = zm; else zi = zm;
        }
        return 0.5f * (zo + zi);
    };
    // side of the skull (unrotated head frame): the ears sit on the real, blended surface
    const auto surfX = [&probe, &probeAn, &hc, hh](float y, float z) {
        float xo = 0.7f, xi = 0.f;
        const auto f = [&](float x) { return anatomySdf(probe, probeAn, hc + Vec3{x, y, z} * hh); };
        if (f(xi) > 0.f) return 0.35f;
        float x = xo;
        while (x > xi && f(x) > 0.f) x -= 0.01f;
        xo = x + 0.01f;
        xi = x;
        for (int it = 0; it < 14; ++it) {
            const float xm = 0.5f * (xo + xi);
            if (f(xm) > 0.f) xo = xm; else xi = xm;
        }
        return 0.5f * (xo + xi);
    };
    // nose: bridge (unlinked) -> tip (linked: the capsule between them is the nasal ridge),
    // nostril wings and carved nostrils; children have small, upturned noses
    // Separate seeded identity channels keep related parts (tip, wings and nostrils)
    // in the same proportions. Variation is bounded to keep the surface probes reliable.
    const float noseS = lerpF(0.65f, 1.f, g) * (1.f + (0.01f + sgn * 0.09f * Dm) * P) *
                        lerpF(0.86f, 1.14f, hash01(bp.seed, 102u)) * (1.f + 0.22f * fc.noseLength); // larger male nose
    // a slender dorsum (narrow capsule from the nasion) ending in a small, defined tip; the
    // wings sit back and low beside the tip (a big tip sphere reads as a bulbous nose)
    const float tipY = yTip, tipZ = surfZ(0.f, tipY) + lerpF(0.025f, 0.042f, g) * noseS *
                        lerpF(0.86f, 1.14f, hash01(bp.seed, 109u));
    const int bridge = feat("noseBridge", head, 0.f, -0.05f, surfZ(0.f, -0.05f) - 0.006f + 0.008f * fc.noseBridge, 0.022f * noseS * (1.f + 0.3f * fc.noseBridge),
                            {0.65f, 1.f, 0.9f}); // narrow dorsum (sheet)
    const int noseTip = b.add("nose", bridge, at(0.f, tipY, tipZ), 0.022f * hh * noseS,
                              {0.78f, 0.75f, 0.85f}, BodyPart::Head); // slim, defined tip (sheet)
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        // nose wing: linked to the tip (the capsule tip -> ala is the alar rim), hugging the tip
        const int ala = feat(sd == 0 ? "alaL" : "alaR", noseTip, sx * 0.031f * noseS * (1.f + 0.3f * fc.noseWidth), yAla, tipZ - 0.045f * noseS,
             0.023f * noseS, {0.9f, 0.8f, 1.1f});
        b.s.nodes[static_cast<std::size_t>(ala)].linkToParent = true;
        b.s.nodes[static_cast<std::size_t>(ala)].radius = 0.016f * hh * noseS * (1.f + 0.12f * fc.noseWidth);
        carve(sd == 0 ? "nostrilL" : "nostrilR", noseTip, sx * 0.024f * noseS * (1.f + 0.3f * fc.noseWidth), yNostril, tipZ - 0.02f * noseS,
              0.0095f * noseS, {1.2f, 0.7f, 1.4f});
    }
    // eyes: deeper in carved, almond-shaped sockets, framed by upper and lower lids
    const float eyeR = lerpF(0.06f, 0.056f, g) * hh * (1.f + 0.04f * fe) * (1.f + 0.16f * fc.eyeSize); // female eyes read larger // ~25 mm eyeball (sheet: wide, open eyes)
    const float er = eyeR / hh;
    // reference heads: eyes at half the head height (top..chin), interpupillary 0.28
    const float ex = 0.138f * lerpF(0.94f, 1.06f, hash01(bp.seed, 103u)) * (1.f + 0.13f * fc.eyeSpacing), ey = eyeLine;
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const std::string suf = sd == 0 ? "L" : "R";
        const float zs = surfZ(ex, ey);
        const Vec3 ec{sx * ex, ey, zs - 1.0f * er};
        carve("socket" + suf, head, ec.x, ec.y + 0.004f, zs + 0.1f * er, 1.3f * er, {1.18f, 0.74f, 0.7f}); // no wider than the lids
        b.add("eye" + suf, head, at(ec.x, ec.y, ec.z), eyeR, {1.f, 1.f, 1.f}, BodyPart::Eye);
        // lid shells offset up/down from the eyeball: they leave a ~0.75 r almond opening
        // (the upper lid droops a little with age)
        const float droop = 0.06f * bp.elderly;
        // lid fissure ~0.42 x eyeball diameter (photos: ~10 mm on a 24 mm eyeball)
        // almond: the upper lid arch peaks slightly toward the nose, the lower lid is flatter
        feat("lidUpper" + suf, head, ec.x - sx * 0.12f * er, ec.y + (0.7f - droop) * er, ec.z, 1.05f * er,
             {1.3f, 1.f, 1.f}); // covers the iris top
        // thin lower lid hugging the eyeball (a full-size shell stood 6-9 mm proud: eye bags)
        feat("lidLower" + suf, head, ec.x + sx * 0.08f * er, ec.y - 0.79f * er, ec.z - 0.21f * er, 0.97f * er,
             {1.26f, 0.60f, 0.94f});
        // almond eye fissure (sheet: ~0.16 head heights wide, ~0.4 of that high), cut through
        // the lids after they are united: the lid margins follow its outline. The upper arch
        // peaks toward the nose, the outer corner sits slightly higher than the inner one.
        const int fis = carve("fissure" + suf, head, ec.x + sx * 0.1f * er, ec.y + 0.06f * er, ec.z + 0.82f * er,
                              1.f * er, {1.1f, (0.35f - 0.03f * ma + 0.04f * fe) * (1.f + 0.35f * fc.eyeOpening), 0.45f}); // slim almond (reference sheet) // stays over the eyeball (inner corner)
        b.s.nodes[static_cast<std::size_t>(fis)].lateCarve = true;
        // brows (heavier with the male brow ridge), cheekbones (+ infant cheek fat)
        const float brow = 0.045f + 0.02f * bp.browRidge;
        // lower, straighter male brows; higher female brows
        const float by = ey + 0.078f - 0.008f * ma + 0.008f * fe + 0.02f * fc.browHeight;
        feat("brow" + suf, head, sx * (ex - 0.008f), by, surfZ(ex - 0.008f, by) - 0.03f, brow, {1.5f, 0.6f, 0.8f}); // (1.8 made a flat shelf across the eye)
        const float ck = lerpF(0.065f, 0.05f, g) * (1.f + 0.45f * bp.babyFat) *
                         (1.f + 0.25f * (bp.fat - 0.35f));
        // cheek "apple" just below the cheekbone (lower cheek fat reads as jowls)
        // cheek apple halfway between eye and nose base (photos); higher it pushes the lower lid up
        feat("cheek" + suf, head, sx * 0.16f, ey - 0.15f, surfZ(0.16f, ey - 0.15f) - 0.07f, 0.8f * ck, {1.1f, 0.85f, 0.8f});
        // ears with a carved concha
        // ear (proportion sheet): top at the eye line, lobe at the nose base -> ~0.2 head
        // heights long, close to the head (seen from the front it barely shows beside the
        // cheeks). Everything below is scaled by es around the ear center.
        const float es = 0.78f * lerpF(0.90f, 1.10f, hash01(bp.seed, 104u)) * (1.f + 0.2f * fc.earSize);
        const float earY = -0.06f; // reference: top at the brows, lobe at the nose base
        const float earX = surfX(earY, -0.03f) + 0.004f; // close to the head (reference)
        const Vec3 ec0 = hc + Vec3{sx * earX * hh, earY * hh, -0.03f * hh};
        const auto E = [&](float x, float y, float z) { return ec0 + Vec3{x, y, z} * (es * hh); };
        const int ear = b.add("ear" + suf, head, E(0.f, 0.01f, 0.f), 0.10f * es * hh, {0.22f, 1.12f, 0.7f},
                              BodyPart::Head);
        // no head -> ear link: that capsule is a cone from the head radius down to the ear
        // and its flank came out through the cheek as a line from the ear to the mouth
        b.s.nodes[static_cast<std::size_t>(ear)].linkToParent = false;
        b.s.nodes[static_cast<std::size_t>(ear)].structural = true;
        // the auricle stands off the head ~12 deg toward the back (rim slightly outward)
        const auto ro = [&](float back) { return sx * (0.008f + 0.2f * back); };
        const int h1 = b.add("helixA" + suf, ear, E(ro(0.f), 0.1f, 0.035f), 0.016f * es * hh, {1.f, 1.f, 1.f},
                             BodyPart::Head);
        b.s.nodes[static_cast<std::size_t>(h1)].linkToParent = false;
        const int h2 = b.add("helixB" + suf, h1, E(ro(0.03f), 0.12f, -0.03f), 0.015f * es * hh, {1.f, 1.f, 1.f},
                             BodyPart::Head);
        const int h3 = b.add("helixC" + suf, h2, E(ro(0.07f), 0.03f, -0.07f), 0.014f * es * hh, {1.f, 1.f, 1.f},
                             BodyPart::Head);
        const int h4 = b.add("helixD" + suf, h3, E(ro(0.05f), -0.07f, -0.05f), 0.013f * es * hh, {1.f, 1.f, 1.f},
                             BodyPart::Head);
        // round, attached lobe (a small, low lobe made the auricle end in a point)
        // (tucked toward the cheek: an outward lobe stood off the head)
        b.add("lobe" + suf, h4, E(-sx * 0.012f, -0.085f, -0.01f), 0.036f * es * hh, {0.45f, 0.75f, 0.9f}, BodyPart::Head);
        const int sc = b.add("scapha" + suf, ear, E(ro(0.035f), 0.02f, -0.045f), 0.065f * es * hh, {0.2f, 1.25f, 0.6f},
                             BodyPart::Head);
        b.s.nodes[static_cast<std::size_t>(sc)].linkToParent = false;
        carve("concha" + suf, ear, sx * (earX + 0.02f * es), earY - 0.015f * es, 0.005f * es, 0.036f * es,
              {0.35f, 0.85f, 0.6f});
    }
    // lips: fuller for women, smaller for children; the lower lip hangs on the chin (jaw)
    const MouthProfile mouth = mouthProfile(bp);
    const float lipS = mouth.fullness * 1.15f; // fuller than the old lips, which sank into the face
    // mouth (photos: closed mouth line at -0.315, width ~0.85 x interpupillary distance):
    // upper lip = central tubercle + two lateral parts tapering to the corners (cupid's bow
    // from the philtrum ridges above the tubercle), fuller lower lip in two lobes, a carved
    // mouth slit that runs out into the corner (commissure) creases
    const float yS = 0.5f * (yLipU + yLipL);                 // stomion (mouth line)
    const float mw = mouth.halfWidth;
    const auto lipZAt = [&](float x, float y, float depth) { return surfZ(x, y) - depth + 0.003f + 0.012f; }; // subtler projection into the skin
    // each lip: full in the middle, tapering in two segments per side toward the corners
    // (uniform cylinders ended in round caps with highlights at the corners)
    const float mx = mw / 0.11f; // width scale of the lip layout
    feat("lipUpper", head, 0.f, yS + 0.02f, lipZAt(0.f, yS + 0.018f, 0.0f), 0.017f * lipS, {1.3f, 0.52f, 0.8f});
    feat("lipLower", chin, 0.f, yS - 0.025f, lipZAt(0.f, yS - 0.025f, 0.002f), 0.021f * lipS, {1.4f, 0.65f, 0.8f});
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const std::string suf = sd == 0 ? "L" : "R";
        const float xa = sx * 0.036f * mx, xb = sx * 0.068f * mx;
        feat("lipUpperA" + suf, head, xa, yS + 0.017f, lipZAt(xa, yS + 0.016f, 0.004f), 0.015f * lipS, {1.5f, 0.55f, 0.75f});
        feat("lipUpperB" + suf, head, xb, yS + 0.011f, lipZAt(xb, yS + 0.011f, 0.011f), 0.011f * lipS, {1.7f, 0.55f, 0.7f});
        feat("lipLowerA" + suf, chin, xa * 1.08f, yS - 0.022f, lipZAt(xa * 1.08f, yS - 0.022f, 0.005f), 0.018f * lipS,
             {1.5f, 0.6f, 0.75f});
        feat("lipLowerB" + suf, chin, xb, yS - 0.012f, lipZAt(xb, yS - 0.012f, 0.011f), 0.011f * lipS, {1.6f, 0.55f, 0.7f});
    }
    // cupid's bow: two upper-lip peaks under the philtrum ridges with a notch between them
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const std::string suf = sd == 0 ? "L" : "R";
        const float xp = sx * 0.015f * mx;
        feat("lipBow" + suf, head, xp, yS + 0.03f, lipZAt(xp, yS + 0.03f, 0.004f), 0.011f * lipS, {1.5f, 0.6f, 0.75f});
    }
    // (philtrum ridges as separate blobs left crease lines at mesh resolution)
    carve("lipNotch", head, 0.f, yS + 0.037f, lipZAt(0.f, yS + 0.037f, -0.002f), 0.006f, {1.1f, 0.9f, 0.8f});
    // the mouth slit (1-2 mm, cut into the lips) running out into the corner creases
    carve("mouthSlit", head, 0.f, yS, lipZAt(0.f, yS, -0.012f), mw * 0.85f, {1.f, 0.05f, 0.3f});
    if (bp.browRidge > 0.1f)
        feat("browRidge", head, 0.f, ey + 0.067f, surfZ(0.f, ey + 0.067f) - 0.04f, 0.05f * (0.4f + 0.6f * bp.browRidge),
             {2.6f, 0.55f, 0.8f});
    // hair volume: a cap shifted up/back (covers skull top/back, leaves the face free);
    // long hair adds strands down the back to the shoulders
    if (bp.hair != HairStyle::Bald && bp.strandHair) {
        // strand hair (hairgen) carries the volume: only a scalp layer just inside the skull,
        // painted in the hair color, so no bald skin shows between the strands
        b.add("hair", head, hc + Vec3{0.f, 0.11f, -0.05f} * hh, rh, Vec3{headEll.x * 0.97f, 0.74f, headEll.z * 0.97f},
              BodyPart::Hair); // above the ears
    } else if (bp.hair != HairStyle::Bald) {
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

    // arms: shoulder (ArmUpper) -> elbow (ArmLower) -> wrist + hand (Hand) in the rigging
    // A-pose of the measurement sheet: upper arm and forearm 40 deg from vertical (arms
    // close to the body fused arm and flank skin; the clips lower the arms, see the bake)
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const std::string suf = sd == 0 ? "L" : "R";
        // (measurement sheet: joint 0.025 H below the shoulder line, slightly behind the trunk centre)
        const Vec3 sh{sx * 0.5f * bp.shoulderWidth, yShoulder - 0.025f * H, (-0.0075f + 0.025f * k) * H};
        // joint ellipsoids ~ the link capsule radius (0.85 r) so joints do not bulge like
        // an action figure's ball joints
        const int s1 = b.add("shoulder" + suf, torso, sh, 1.1f * bp.upperArmR, {0.92f, 0.92f, 0.92f},
                             BodyPart::ArmUpper);
        const float aS = std::sin(kHumanArmPoseRad), aC = std::cos(kHumanArmPoseRad);
        const Vec3 el = sh + Vec3{sx * aS * bp.upperArm, -aC * bp.upperArm, -0.02f * bp.upperArm};
        const int s2 = b.add("elbow" + suf, s1, el, 0.75f * bp.upperArmR, {0.86f, 0.86f, 0.86f}, BodyPart::ArmLower);
        const Vec3 wr = el + Vec3{sx * aS * 0.99f * bp.forearm, -aC * 0.99f * bp.forearm, 0.12f * bp.forearm};
        const int s3 = b.add("wrist" + suf, s2, wr, bp.wristR, {0.88f, 0.88f, 0.88f}, BodyPart::Hand);
        b.add("hand" + suf, s3, wr + Vec3{sx * aS * 0.55f * bp.hand, -aC * 0.55f * bp.hand, 0.03f * bp.hand}, 0.24f * bp.hand,
              {0.42f, 1.25f, 0.95f}, BodyPart::Hand);
    }

    // legs: hip (LegUpper) -> knee (LegLower) -> ankle (Foot) -> toe + heel
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const std::string suf = sd == 0 ? "L" : "R";
        // sheet: hip joints 0.0529 H (man) / 0.0585 H (woman) off centre, knees x1.14 / x1.10,
        // ankles x1.285 / x1.245 of that
        const float hx = sx * lerpF(0.26f, 0.25165f + sgn * 0.01285f * Dm, bp.puberty) * bp.hipWidth;
        const Vec3 hip{hx, yHip, -0.004f * H};
        const int l1 = b.add("hip" + suf, pelvis, hip, bp.thighR, {1.f, 1.f, 1.f}, BodyPart::LegUpper);
        // knees and ankles slightly outside the hips (sheet stance: 0.108 / 0.122 m vs 0.095)
        const Vec3 kn{hx * lerpF(1.1f, 1.12f + sgn * 0.02f * Dm, bp.puberty), yHip - bp.thigh, 0.010f * H + 0.012f * H * bp.elderly};
        const int l2 = b.add("knee" + suf, l1, kn, bp.kneeR, {0.9f, 0.9f, 0.9f}, BodyPart::LegLower);
        const Vec3 an{hx * lerpF(1.2f, 1.265f + sgn * 0.02f * Dm, bp.puberty), bp.ankleHeight, -0.004f * H};
        const int l3 = b.add("ankle" + suf, l2, an, bp.ankleR, {1.f, 1.f, 1.f}, BodyPart::Foot);
        const float toeR = 0.19f * bp.footLength;
        b.add("toe" + suf, l3, {an.x + sx * 0.01f * H, 0.55f * toeR, an.z + 0.55f * bp.footLength}, toeR,
              {0.82f, 0.48f, 1.6f}, BodyPart::Foot);
        const float heelR = 0.16f * bp.footLength;
        b.add("heel" + suf, l3, {an.x, heelR, an.z - 0.12f * bp.footLength}, heelR, {0.9f, 1.f, 1.1f},
              BodyPart::Foot);
    }
    (void)torso;
    // crisp face: the head and all its features blend with a small radius (the body's skin
    // blend radius would inflate the skull ~3 cm and swallow sockets, lids and lips)
    for (std::size_t i = 0; i < b.s.nodes.size(); ++i) {
        int a = static_cast<int>(i);
        while (a >= 0 && a != head) a = b.s.nodes[static_cast<std::size_t>(a)].parent;
        if (a != head) continue;
        const std::string& nm = b.s.nodes[i].name;
        // skull/jaw/chin/ears blend softly (no creases), small features stay crisp
        const bool structure = nm == "head" || nm == "cranium" || nm == "chin" || nm == "jawL" || nm == "jawR" ||
                               nm == "occiput" || nm == "forehead" || nm == "jawLineL" || nm == "jawLineR" ||
                               nm == "zygoL" || nm == "zygoR" || nm == "maxilla";
        // the lower face (jaw, chin, dental arch) melts in with a softer radius: with the skull
        // radius it left a visible step between mid face and chin
        // (the mandible line under the chin stays crisp: structure radius, not this one)
        const bool lowerFace = nm == "chin" || nm == "jawL" || nm == "jawR" || nm == "maxilla" || nm == "faceMass";
        // soft-tissue features between the bones (cheek fat, nose wings, brows, brow ridge)
        // blend medium: crisp they left visible seams (curvature lines) at 1 mm resolution
        const bool soft = nm.rfind("cheek", 0) == 0 || nm.rfind("brow", 0) == 0 ||
                          nm.rfind("ala", 0) == 0 || nm == "noseBridge";
        // the auricle stays thin: with the soft radius (~2 cm) its small rim spheres swelled
        // into a thick disc standing off the head
        const bool lip = nm.rfind("lip", 0) == 0;
        // the shortened skull ellipsoid ends across the cheeks: blended like the jaw, else its
        // lower edge shows as a ridge from the ear to the mouth corner
        const bool skullBase = nm == "head";
        const bool zygo = nm == "zygoL" || nm == "zygoR";
        b.s.nodes[i].blend = b.s.nodes[i].part == BodyPart::Hair ? 0.6f
                             : (lowerFace || skullBase)           ? 1.15f
                             : zygo                               ? 0.9f
                             : structure                          ? 0.72f
                             : soft                               ? 0.45f
                             : lip                                ? 0.42f  // smooth lip bodies; the sharp vermilion border is painted (crisper showed the single blobs)
                                                                  : 0.2f;
    }
    for (SkeletonNode& nd : b.s.nodes) // features added after the probe (eyes, hair, ears)
        if (nd.parent == head && nd.linkToParent && !nd.carve) {
            nd.linkToParent = false;
            nd.structural = true;
        }
    Skeleton s = std::move(b.s);
    s.finalize();
    if (bp.anatomical) {
        addHumanAnatomy(s, bp);
        addHumanSheetSkin(s, bp);
    }
    return s;
}

Skeleton poseHumanJaw(const Skeleton& rest, float angleRadians) {
    Skeleton posed = rest;
    int jaw = -1, slit = -1;
    for (int i = 0; i < static_cast<int>(posed.nodes.size()); ++i) {
        if (posed.nodes[i].name == "jawHinge") jaw = i;
        if (posed.nodes[i].name == "mouthSlit") slit = i;
    }
    const float angle = fuhgl::math::clamp(angleRadians, 0.f, 0.45f);
    if (jaw < 0 || angle <= 0.f) return posed;
    rotateSubtree(posed, jaw, fuhgl::math::fromAxisAngle(angle, {1.f, 0.f, 0.f}));
    if (slit >= 0) {
        // Extend the mouth opening along the moving lower jaw while keeping
        // the upper teeth stationary. Skin, bone and teeth share this opening.
        auto& mouth = posed.nodes[slit];
        const float amount = angle / 0.45f;
        mouth.offset.y -= 0.38f * mouth.radius * amount;
        mouth.ellipsoid.y += 0.65f * amount;
        mouth.ellipsoid.z = std::fmax(mouth.ellipsoid.z, 1.4f * amount);
        mouth.lateCarve = true;
    }
    posed.finalize();
    return posed;
}

Skeleton humanArmRestPosture(const Skeleton& rest) {
    Skeleton s = rest;
    for (const char* nm : {"shoulderL", "shoulderR"}) {
        int sh = -1, el = -1;
        for (std::size_t i = 0; i < s.nodes.size(); ++i) {
            if (s.nodes[i].name == nm) sh = static_cast<int>(i);
            if (s.nodes[i].name == (nm[8] == 'L' ? "elbowL" : "elbowR")) el = static_cast<int>(i);
        }
        if (sh < 0 || el < 0) continue;
        const Vec3 d = s.worldPos(el) - s.worldPos(sh);
        const float sx = s.worldPos(sh).x > 0.f ? 1.f : -1.f;
        const float a = sx * (kHumanArmRestRad - std::atan2(sx * d.x, -d.y));
        rotateSubtree(s, sh, fuhgl::math::fromAxisAngle(a, Vec3{0.f, 0.f, 1.f}));
    }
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
    if (bp.anatomical) {
        // skin over the muscle layer: a moderate hull radius (overlapping bellies swell with a
        // large one) + subcutaneous fat (women more, smoother contours)
        const bool female = bp.sex == Sex::Female;
        an.tissueSkinK = an.skinBlendK * (0.7f + 0.22f * bp.fat + (female ? 0.12f * bp.puberty : 0.f));
        an.fatThickness += 0.0025f * H * (female ? 1.f + 0.8f * bp.puberty : 1.f) * (0.6f + bp.fat);
    }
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
    // the ramp is authored in sRGB; shading is linear (sRGB values used as linear albedo gave
    // the pale porcelain look): measured light skin albedo is ~0.6 / 0.4 / 0.3 (linear)
    // calibrated on the reference sheet under the studio lights (cheek hue ~20 deg, saturation
    // ~0.33, value ~0.72): rosier and darker than the plain conversion
    L.skin = Vec3{std::pow(L.skin.x, 2.2f) * 0.72f, std::pow(L.skin.y, 2.2f) * 0.63f, std::pow(L.skin.z, 2.2f) * 0.76f};
    {
        const float lum = 0.2126f * L.skin.x + 0.7152f * L.skin.y + 0.0722f * L.skin.z;
        L.skin = fuhgl::math::lerp(L.skin, Vec3{lum, lum, lum}, 0.22f) * 1.08f; // saturation ~0.3
    }
    L.skin = fuhgl::math::lerp(L.skin, Vec3{0.80f, 0.74f, 0.70f} * (L.skin.x + 0.1f), 0.15f * elderly);
    L.lips = fuhgl::math::lerp(L.skin, Vec3{0.58f, 0.22f, 0.24f} * (0.55f + 0.5f * L.skin.x), 0.56f); // preserve the underlying skin tone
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
    if (d <= 0.f) return look; // a fresh zombie retains its living appearance
    const auto sicken = [d](const Vec3& c, float hue, float satMul, float valMul, float minSat) {
        Hsv h = rgbToHsv(c);
        h.h = lerpHue(h.h, hue, 0.8f * d);
        h.s = clamp01(lerpF(h.s, std::fmax(minSat, h.s * satMul), d));
        h.v = clamp01(h.v * lerpF(1.f, valMul, d));
        return hsvToRgb(h);
    };
    z.skin = sicken(look.skin, 95.f, 0.7f, 0.44f, 0.34f); // reference: clearly green
    z.lips = fuhgl::math::lerp(look.lips, Vec3{0.24f, 0.17f, 0.21f}, d);
    z.iris = fuhgl::math::lerp(look.iris, Vec3{0.80f, 0.82f, 0.74f}, d); // milky
    z.sclera = fuhgl::math::lerp(look.sclera, Vec3{0.74f, 0.70f, 0.50f}, d);
    z.hair = sicken(look.hair, 40.f, 0.5f, 0.8f, 0.f);
    z.hairDensity = look.hairDensity * (1.f - 0.65f * d);
    // clothes keep their hue (still recognizable as clothing), just faded and grimy
    const auto fade = [d](const Vec3& c) {
        Hsv h = rgbToHsv(c);
        h.s *= 1.f - 0.4f * d;
        h.v *= 1.f - 0.3f * d;
        return hsvToRgb(h);
    };
    z.top = fade(look.top);
    z.bottom = fade(look.bottom);
    // monster reference "Zombie": bare torso, dark torn trousers ending raggedly at mid-shin
    if (!look.nude && d > 0.f) {
        z.clothing = Clothing::Pants;
        z.waistBand = 0.565f;
        z.hem = 0.215f;
        z.hemJag = 0.035f;
        z.bottom = fuhgl::math::lerp(fade(look.bottom), Vec3{0.032f, 0.026f, 0.021f}, 0.9f);
    }
    z.shoes = fade(look.shoes);
    z.rot = std::fmax(look.rot, d);
    z.blood = std::fmax(look.blood, 0.85f * d);
    z.dirt = std::fmax(look.dirt, 0.70f * d);
    z.torn = std::fmax(look.torn, 0.55f * d);
    if (z.clothing == Clothing::Pants) { // dark, worn trousers: torn at the hem, few holes
        z.dirt = std::fmax(look.dirt, 0.03f * d);
        z.torn = std::fmax(look.torn, 0.1f * d);
    }
    z.roughness = lerpF(look.roughness, 0.7f, d);
    return z;
}

// --- 9. fantasy modes (robot, warrior, vampire, demon) ------------------------------------

namespace {

/// @brief Lowest point of the skeleton (feet on the floor = 0) — used to put the elongated
/// vampire back onto the ground after its limbs grew.
float skeletonLowest(const Skeleton& skel) {
    float bottom = 1e9f;
    for (int i = 0; i < static_cast<int>(skel.nodes.size()); ++i) {
        const SkeletonNode& nd = skel.nodes[static_cast<std::size_t>(i)];
        if (nd.noGeometry || nd.carve) continue; // only what is meshed stands on the floor
        bottom = std::fmin(bottom, skel.worldPos(i).y - nd.radius * nd.ellipsoid.y);
    }
    return bottom;
}

/// @brief Vertical extent of the skeleton (head top minus the lowest heel) — the absolute
/// size the mode details (panel pitch, plates, fangs) scale with.
float skeletonHeight(const Skeleton& skel) {
    float top = -1e9f;
    for (int i = 0; i < static_cast<int>(skel.nodes.size()); ++i) {
        const SkeletonNode& nd = skel.nodes[static_cast<std::size_t>(i)];
        top = std::fmax(top, skel.worldPos(i).y + nd.radius * nd.ellipsoid.y);
    }
    return std::fmax(0.3f, top - skeletonLowest(skel));
}

/// @brief Index of the node with that name, -1 when the skeleton has none.
int nodeNamed(const Skeleton& skel, const std::string& name) {
    for (int i = 0; i < static_cast<int>(skel.nodes.size()); ++i)
        if (skel.nodes[i].name == name) return i;
    return -1;
}

/// @brief Appends a hard-edged bone node (warrior plate, vampire fang) at the world point
/// `at`, hanging off `parent`. Bone nodes are unioned outside the skin layer, so they read as
/// separate plates instead of melting into the body.
void addBonePart(Skeleton& skel, const std::string& name, int parent, const Vec3& at,
                 float radius, const Vec3& ellipsoid) {
    if (parent < 0) return;
    skel.addNode(name, parent, at - skel.worldPos(parent), radius, ellipsoid, BodyPart::Bone);
}

/// @brief Limbs whose radius and length the modes rescale (hands and feet keep their shape).
bool isLimb(BodyPart part) {
    return part == BodyPart::ArmUpper || part == BodyPart::ArmLower ||
           part == BodyPart::LegUpper || part == BodyPart::LegLower;
}

/// @brief Joint nodes that become actuator housings (robot) and expose mechanics (plating).
bool isJointName(const std::string& name) {
    return name.rfind("shoulder", 0) == 0 || name.rfind("elbow", 0) == 0 ||
           name.rfind("wrist", 0) == 0 || name.rfind("hip", 0) == 0 ||
           name.rfind("knee", 0) == 0 || name.rfind("ankle", 0) == 0;
}

/// @brief Robot armor shell at the world point `p`: matte panels with silver seams (rings
/// around the limbs, a vertical seam grid around the body axis), a brushed grain, and open
/// actuator gaps around the joints where the shell recedes.
Vec3 robotShell(const HumanLook& look, const Vec3& p, float H, const std::vector<Vec3>& joints,
                float fine, float coarse, bool exposedMechanics) {
    const float pitch = 0.085f * H;
    const float cell = p.y / pitch;
    const float ring = std::fabs(cell - std::floor(cell) - 0.5f) * 2.f;
    const float around = std::atan2(p.z, p.x) / kTwoPi + 0.5f;
    const float across = std::fabs(std::fmod(around * 6.f, 1.f) - 0.5f) * 2.f;
    const float seam = std::fmax(fuhgl::math::smoothstep(0.94f, 1.f, ring),
                                0.85f * fuhgl::math::smoothstep(0.965f, 1.f, across));
    Vec3 col = look.plateColor * (0.90f + 0.14f * coarse + 0.05f * fine);
    col = fuhgl::math::lerp(col, look.seamColor, 0.85f * seam);
    col = fuhgl::math::lerp(col, look.plateColor * 0.45f,
                           0.7f * fuhgl::math::smoothstep(0.985f, 1.f, ring));
    if (exposedMechanics && !joints.empty()) {
        float nearest = 1e9f;
        for (const Vec3& j : joints) nearest = std::fmin(nearest, fuhgl::math::length(p - j));
        const float gap = 1.f - fuhgl::math::smoothstep(0.5f, 1.f, nearest / (0.022f * H));
        const float cable = 0.72f + 0.28f * std::sin(nearest * 900.f / H + 6.f * fine);
        col = fuhgl::math::lerp(col, look.mechColor * cable * (0.75f + 0.4f * coarse),
                                0.9f * gap * (1.f - 0.3f * seam));
    }
    return col;
}

/// @brief Lofted skin (measurement sheet) scaled for a mode's build: arm / leg tube radii and
/// the chest cross sections (waist .. neck, peaking at the chest). The muscle layer does not
/// shape a lofted skin, so a heavier or leaner build has to reach the loft itself.
void scaleLoft(Skeleton& skel, float arm, float leg, float chestW, float chestD) {
    if (!skel.loft) return;
    auto L = std::make_shared<LoftSkin>(*skel.loft);
    const auto isArm = [&](int j) {
        const std::string& n = skel.nodes[static_cast<std::size_t>(j)].name;
        return n.rfind("shoulder", 0) == 0 || n.rfind("elbow", 0) == 0;
    };
    for (LoftSkin::Tube& t : L->tubes)
        for (float& r : t.r) r *= isArm(t.a) ? arm : leg;
    const float y0 = skel.worldPos(L->spine[1]).y, y1 = skel.worldPos(L->spine[2]).y, y2 = skel.worldPos(L->spine[3]).y;
    for (LoftSkin::Slice& sl : L->trunk) {
        float w = 0.f;
        if (sl.y > y0 && sl.y <= y1) w = (sl.y - y0) / std::fmax(1e-4f, y1 - y0);
        else if (sl.y > y1 && sl.y < y2) w = 1.f - 0.5f * (sl.y - y1) / std::fmax(1e-4f, y2 - y1);
        sl.halfWidth *= 1.f + (chestW - 1.f) * w;
        sl.halfDepth *= 1.f + (chestD - 1.f) * w;
    }
    skel.loft = L;
}

/// @brief z of the back surface of the lofted trunk at height y (rest frame).
float loftBackZ(const Skeleton& skel, float y, float fallback) {
    if (!skel.loft || skel.loft->trunk.size() < 2) return fallback;
    const auto& T = skel.loft->trunk;
    std::size_t i = 0;
    while (i + 2 < T.size() && y > T[i + 1].y) ++i;
    const float t = clamp01((y - T[i].y) / std::fmax(1e-5f, T[i + 1].y - T[i].y));
    return lerpF(T[i].zMid - T[i].halfDepth, T[i + 1].zMid - T[i + 1].halfDepth, t);
}

/// @brief Demon (monster reference "Daemon" / "Daemon_mit_Fluegeln"), built in the layer
/// order joints -> skeleton -> muscles -> skin -> hair. Positions are the reference's, in
/// units of its image height (head top at 0.971 = stature, horn tips at 1.0), z + = front.
void demonSkeleton(Skeleton& skel, const HumanModeParams& mp, float s, float H) {
    const float k = H / 0.971f;
    const auto W = [k](float x, float y, float z) { return Vec3{x * k, y * k, z * k}; };
    // a node at the world point `at`; `link` = capsule to the parent, else a free (structural) shape
    const auto add = [&](const std::string& name, int parent, const Vec3& at, float r, const Vec3& ell, BodyPart part,
                         bool link, float blend = 1.f) {
        if (parent < 0) return -1;
        const int i = skel.addNode(name, parent, at - skel.worldPos(parent), r, ell, part, blend);
        SkeletonNode& nd = skel.nodes[static_cast<std::size_t>(i)];
        nd.linkToParent = link;
        nd.structural = !link;
        skel.finalize(); // world positions for the next child (Body nodes keep their indices)
        return nodeNamed(skel, name);
    };
    const int pelvis = nodeNamed(skel, "pelvis"), torso = nodeNamed(skel, "torso"), head = nodeNamed(skel, "head");
    const Vec3 hc = head >= 0 ? skel.worldPos(head) : Vec3{0.f, H * 0.93f, 0.f};
    // head features hang on the eye line (reference: eyes at 0.908): our head proportions
    // differ from the reference's a little, the horns must still grow out of the forehead
    const int eyeN = nodeNamed(skel, "eyeL");
    const float dyEye = eyeN >= 0 ? skel.worldPos(eyeN).y - 0.908f * k : 0.f;
    // fingertips / ears before nodes are added (tissue indices move with every finalize)
    Vec3 tips[2][5];
    Vec3 hands[2];
    for (int sd = 0; sd < 2; ++sd) {
        const std::string S = sd == 0 ? "L" : "R";
        for (int m = 0; m < 4; ++m) {
            const int t = nodeNamed(skel, "finger" + std::to_string(m) + S + "_4");
            tips[sd][m] = t >= 0 ? skel.worldPos(t) : Vec3{};
        }
        const int th = nodeNamed(skel, "thumb" + S + "_3");
        tips[sd][4] = th >= 0 ? skel.worldPos(th) : Vec3{};
        const int wr = nodeNamed(skel, "wrist" + S);
        hands[sd] = wr >= 0 ? skel.worldPos(wr) : Vec3{};
    }

    // 1. joints: tail chain off the pelvis, wing joints off the chest (rig joints, so both
    // follow the body and can be animated)
    {
        const float tp[8][4] = {{0.f, 0.505f, -0.050f, 0.016f},  {0.004f, 0.46f, -0.100f, 0.013f},
                                {0.010f, 0.40f, -0.125f, 0.011f}, {0.018f, 0.34f, -0.140f, 0.010f},
                                {0.030f, 0.28f, -0.150f, 0.009f}, {0.050f, 0.225f, -0.160f, 0.008f},
                                {0.078f, 0.19f, -0.180f, 0.007f}, {0.098f, 0.176f, -0.198f, 0.006f}};
        int prev = pelvis;
        for (int i = 0; i < 8; ++i) {
            const float sc = i == 0 ? 1.f : s;
            prev = add("tail" + std::to_string(i), prev, W(tp[i][0], tp[i][1], tp[i][2]), tp[i][3] * k * (0.5f + 0.5f * sc),
                       {1.f, 1.f, 1.f}, BodyPart::Tail, i > 0, i == 0 ? 1.f : 0.5f);
        }
    }
    if (mp.wings) {
        for (int sd = 0; sd < 2; ++sd) {
            const float sx = sd == 0 ? -1.f : 1.f;
            const std::string S = sd == 0 ? "L" : "R";
            const float ws = 0.4f + 0.6f * s; // span grows with the strength
            const auto P = [&](float x, float y, float z) {
                const Vec3 root = W(sx * 0.045f, 0.745f, -0.055f);
                return root + (W(sx * x, y, z) - root) * ws;
            };
            const int root = add("wingRoot" + S, torso, P(0.045f, 0.745f, -0.055f), 0.014f * k, {1.f, 1.f, 1.f}, BodyPart::Fin,
                                 false, 0.3f);
            const int wr = add("wingWrist" + S, root, P(0.262f, 0.972f, -0.118f), 0.010f * k, {1.f, 1.f, 1.f}, BodyPart::Fin,
                               true, 0.3f);
            add("wingOuter" + S, wr, P(0.365f, 0.808f, -0.125f), 0.0035f * k, {1.f, 1.f, 1.f}, BodyPart::Fin, true, 0.3f);
            add("wingLow" + S, wr, P(0.330f, 0.628f, -0.123f), 0.003f * k, {1.f, 1.f, 1.f}, BodyPart::Fin, true, 0.3f);
            add("wingBottom" + S, wr, P(0.215f, 0.553f, -0.110f), 0.003f * k, {1.f, 1.f, 1.f}, BodyPart::Fin, true, 0.3f);
            add("wingInner" + S, wr, P(0.078f, 0.600f, -0.060f), 0.003f * k, {1.f, 1.f, 1.f}, BodyPart::Fin, true, 0.3f);
            add("wingClaw" + S, wr, P(0.263f, 0.997f, -0.118f), 0.0012f * k, {1.f, 1.f, 1.f}, BodyPart::Fin, true, 0.3f);
        }
    }

    // 2. skeleton: horns out of the skull (keratin over a bone core: hard-edged bone parts)
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const std::string S = sd == 0 ? "L" : "R";
        const float hp[5][4] = {{0.032f, 0.930f, 0.030f, 0.013f}, {0.056f, 0.953f, 0.022f, 0.011f},
                                {0.071f, 0.974f, 0.012f, 0.0085f}, {0.072f, 0.989f, 0.002f, 0.005f},
                                {0.064f, 1.000f, -0.006f, 0.0012f}};
        const Vec3 base = Vec3{sx * hp[0][0] * k, hp[0][1] * k + dyEye, hc.z + hp[0][2] * k};
        int prev = head;
        for (int i = 0; i < 5; ++i) {
            const Vec3 pt{sx * hp[i][0] * k, hp[i][1] * k + dyEye, hc.z + hp[i][2] * k};
            prev = add("horn" + S + std::to_string(i), prev, base + (pt - base) * s, hp[i][3] * k * (0.6f + 0.4f * s),
                       {1.f, 1.f, 1.f}, BodyPart::Bone, i > 0);
        }
    }

    // 3. muscles: heavy, V-shaped build (broad chest, thick arms); the lofted skin follows
    for (SkeletonNode& nd : skel.nodes)
        if (nd.layer == TissueLayer::Muscle && nd.part != BodyPart::Head) nd.radius *= 1.f + 0.12f * s;
    scaleLoft(skel, 1.f + 0.24f * s, 1.f + 0.07f * s, 1.f + 0.11f * s, 1.f + 0.07f * s);

    // 4. skin: pointed ears, back spines, claws, hooves, fangs, wing membranes
    for (int i = 0; i < static_cast<int>(skel.nodes.size()); ++i) {
        SkeletonNode& nd = skel.nodes[static_cast<std::size_t>(i)];
        if (nd.name == "earL" || nd.name == "earR") nd.ellipsoid = fuhgl::math::lerp(nd.ellipsoid, Vec3{0.30f, 1.35f, 0.72f}, s);
        if (nd.part == BodyPart::Hair) { // bald
            nd.radius *= lerpF(1.f, 0.04f, clamp01(1.6f * s));
            nd.ellipsoid = nd.ellipsoid * lerpF(1.f, 0.3f, clamp01(1.6f * s));
        }
    }
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const std::string S = sd == 0 ? "L" : "R";
        const int ear = nodeNamed(skel, "ear" + S);
        if (ear >= 0) { // elf-like point, out and up to the brow line
            const Vec3 e = skel.worldPos(ear);
            const Vec3 tip{sx * 0.072f * k, 0.934f * k + dyEye, e.z - 0.014f * k};
            const int e0 = add("earPoint" + S + "0", ear, e + Vec3{sx * 0.002f * k, 0.008f * k, -0.002f * k}, 0.0065f * k,
                               {0.45f, 1.f, 1.f}, BodyPart::Head, false, 0.3f);
            add("earPoint" + S + "1", e0, e + (tip - e) * s, 0.0012f * k, {1.f, 1.f, 1.f}, BodyPart::Head, true, 0.3f);
        }
        // claws on the fingertips (dark keratin points along the finger)
        const int hand = nodeNamed(skel, "hand" + S);
        for (int m = 0; m < 5; ++m) {
            const Vec3 t = tips[sd][m];
            if (hand < 0 || fuhgl::math::length(t) < 1e-6f) continue;
            const Vec3 dir = fuhgl::math::normalize(t - hands[sd]);
            const int c0 = add("claw" + S + std::to_string(m) + "a", hand, t, 0.0032f * k, {1.f, 1.f, 1.f}, BodyPart::Bone, false);
            add("claw" + S + std::to_string(m) + "b", c0, t + dir * (0.012f * k * s), 0.0006f * k, {1.f, 1.f, 1.f},
                BodyPart::Bone, true);
        }
    }
    // hooves instead of human feet: the foot tissue goes, a keratin hoof ends the shin
    for (SkeletonNode& nd : skel.nodes)
        if (nd.part == BodyPart::Foot && nd.layer != TissueLayer::Body && s > 0.5f) nd.noGeometry = true;
    for (int sd = 0; sd < 2; ++sd) {
        const std::string S = sd == 0 ? "L" : "R";
        const int an = nodeNamed(skel, "ankle" + S), kn = nodeNamed(skel, "knee" + S);
        if (an < 0 || s <= 0.5f) continue;
        float rAnkle = 0.012f * k;
        if (skel.loft)
            for (const LoftSkin::Tube& t : skel.loft->tubes)
                if (t.a == kn) rAnkle = t.r[8];
        const Vec3 A = skel.worldPos(an);
        const int h0 = add("hoof" + S + "0", an, Vec3{A.x, A.y + 0.004f * k, A.z + 0.002f * k}, 1.1f * rAnkle / 0.85f,
                           {1.f, 1.f, 1.f}, BodyPart::Bone, false);
        // sole exactly on the floor (centre = radius * ell.y)
        add("hoof" + S + "1", h0, Vec3{A.x, 0.021f * k * 0.8f, A.z + 0.012f * k}, 0.021f * k, {1.1f, 0.8f, 1.55f},
            BodyPart::Bone, true);
    }
    // back spines along the thoracic spine, pointing back and a little up
    {
        const float sy[6] = {0.735f, 0.708f, 0.681f, 0.654f, 0.627f, 0.600f};
        const float sl[6] = {0.022f, 0.030f, 0.032f, 0.030f, 0.026f, 0.020f};
        for (int i = 0; i < 6; ++i) {
            const float y = sy[i] * k;
            const float zb = loftBackZ(skel, y, -0.07f * k) + 0.004f * k;
            const float L = sl[i] * k * s, r = (0.0055f + 0.08f * sl[i]) * k * (0.6f + 0.4f * s);
            const int b = add("dspine" + std::to_string(i), torso, Vec3{0.f, y, zb}, r, {1.f, 1.f, 1.f}, BodyPart::Bone, false);
            add("dspine" + std::to_string(i) + "t", b, Vec3{0.f, y + 0.35f * L, zb - L}, 0.0008f * k, {1.f, 1.f, 1.f},
                BodyPart::Bone, true);
        }
    }
    // tail tip: flat arrowhead (flat in x, like the reference side view)
    {
        const int t7 = nodeNamed(skel, "tail7");
        const int a = add("tailSpade0", t7, W(0.106f, 0.180f, -0.210f), 0.026f * k * (0.5f + 0.5f * s), {0.3f, 0.75f, 1.f},
                          BodyPart::Bone, false);
        add("tailSpade1", a, W(0.116f, 0.170f, -0.246f), 0.0012f * k, {1.f, 1.f, 1.f}, BodyPart::Bone, true);
    }
    // fangs over the lower lip
    const int lipU = nodeNamed(skel, "lipUpper");
    const float hh = H / 7.5f;
    for (int sd = 0; sd < 2 && lipU >= 0; ++sd) {
        const float side = sd == 0 ? -1.f : 1.f;
        addBonePart(skel, sd == 0 ? "fangL" : "fangR", lipU,
                    skel.worldPos(lipU) + Vec3{side * 0.06f * hh, -0.030f * hh, 0.012f * hh}, 0.006f * hh * (0.5f + s),
                    {0.7f, 2.3f, 0.7f});
    }
    skel.finalize();
    // ragged shorts of the reference: loose legwear volume down to the hem (look: 0.345)
    addHumanPants(skel, H, 0.555f, 0.345f, 1.f + 0.15f * s);
    // wing membranes between the wing joints (fan from the wrist)
    if (mp.wings) {
        for (const char* S : {"L", "R"}) {
            const std::string sf(S);
            Skeleton::Membrane m;
            m.halfThickness = 0.003f * k;
            for (const char* nm : {"wingWrist", "wingOuter", "wingLow", "wingBottom", "wingInner", "wingRoot"}) {
                const int j = nodeNamed(skel, nm + sf);
                if (j >= 0) m.ring.push_back(j);
            }
            if (m.ring.size() >= 3) skel.membranes.push_back(m);
        }
    }
}

} // namespace

void modeSkeleton(Skeleton& skel, const HumanModeParams& mp) {
    const float s = clamp01(mp.strength);
    if (mp.mode == HumanMode::Normal || s <= 0.f || skel.nodes.empty()) return;
    if (!skel.finalized()) skel.finalize();
    const float H = skeletonHeight(skel);
    const float hh = H / 7.5f; // head height: unit of the face details
    const int kept = static_cast<int>(skel.nodes.size());

    if (mp.mode == HumanMode::Robot) {
        for (int i = 0; i < kept; ++i) {
            SkeletonNode& nd = skel.nodes[static_cast<std::size_t>(i)];
            if (nd.name == "neck" || nd.name == "head") nd.offset.z *= 1.f - 0.9f * s;
            if (isJointName(nd.name)) { // flat, wide actuator housings instead of ball joints
                nd.noGeometry = false; // anatomical bodies: the housing shows again over the tissue
                nd.radius *= 1.f + 0.12f * s;
                nd.ellipsoid = fuhgl::math::lerp(nd.ellipsoid, Vec3{1.30f, 0.72f, 1.30f}, s);
            }
            if (nd.part == BodyPart::Hair) { // no scalp hair under the shell
                nd.radius *= lerpF(1.f, 0.04f, clamp01(1.6f * s));
                nd.ellipsoid = nd.ellipsoid * lerpF(1.f, 0.3f, clamp01(1.6f * s));
            }
        }
    } else if (mp.mode == HumanMode::Warrior) {
        for (int i = 0; i < kept; ++i) {
            SkeletonNode& nd = skel.nodes[static_cast<std::size_t>(i)];
            if (nd.name == "torso") nd.ellipsoid.x *= 1.f + 0.06f * s;      // broader chest
            if (nd.name.rfind("shoulder", 0) == 0) {
                nd.offset.x *= 1.f + 0.07f * s;
                nd.radius *= 1.f + 0.10f * s;
            }
            if (nd.name == "neck") nd.radius *= 1.f + 0.09f * s;
            if (isLimb(nd.part)) nd.radius *= 1.f + 0.15f * s;              // dense musculature
            if (nd.layer == TissueLayer::Muscle && nd.part != BodyPart::Head)   // anatomical bodies
                nd.radius *= 1.f + 0.12f * s;
            if (nd.part == BodyPart::Hand) nd.radius *= 1.f + 0.08f * s;
        }
        scaleLoft(skel, 1.f + 0.15f * s, 1.f + 0.10f * s, 1.f + 0.06f * s, 1.f + 0.04f * s);
        if (mp.boneArmor) {
            for (int sd = 0; sd < 2; ++sd) {
                const std::string suf = sd == 0 ? "L" : "R";
                const float side = sd == 0 ? -1.f : 1.f;
                const int sh = nodeNamed(skel, "shoulder" + suf);
                const int el = nodeNamed(skel, "elbow" + suf);
                const int wr = nodeNamed(skel, "wrist" + suf);
                const int kn = nodeNamed(skel, "knee" + suf);
                const int an = nodeNamed(skel, "ankle" + suf);
                if (sh >= 0) { // shoulder cap
                    const float r = skel.nodes[static_cast<std::size_t>(sh)].radius;
                    addBonePart(skel, "shoulderPlate" + suf, sh,
                                skel.worldPos(sh) + Vec3{side * 0.35f * r, 0.5f * r, 0.f},
                                1.1f * r * (0.6f + 0.6f * s), {1.35f, 0.55f, 1.05f});
                }
                if (el >= 0 && wr >= 0) { // forearm greave
                    const Vec3 a = skel.worldPos(el), b = skel.worldPos(wr);
                    const float r = skel.nodes[static_cast<std::size_t>(el)].radius;
                    addBonePart(skel, "forearmPlate" + suf, el,
                                a + (b - a) * 0.45f + Vec3{side * 0.45f * r, 0.f, 0.3f * r},
                                0.9f * r * (0.6f + 0.6f * s), {0.85f, 2.1f, 0.85f});
                }
                if (kn >= 0 && an >= 0) { // shin plate
                    const Vec3 a = skel.worldPos(kn), b = skel.worldPos(an);
                    const float r = skel.nodes[static_cast<std::size_t>(kn)].radius;
                    addBonePart(skel, "shinPlate" + suf, kn,
                                a + (b - a) * 0.5f + Vec3{0.f, 0.f, 0.45f * r},
                                0.8f * r * (0.6f + 0.6f * s), {0.95f, 2.4f, 0.9f});
                }
            }
        }
    } else if (mp.mode == HumanMode::Demon) {
        demonSkeleton(skel, mp, s, H);
    } else if (mp.mode == HumanMode::Vampire) {
        for (int i = 0; i < kept; ++i) {
            SkeletonNode& nd = skel.nodes[static_cast<std::size_t>(i)];
            if (isLimb(nd.part)) nd.offset = nd.offset * (1.f + 0.05f * s);  // elongated limbs
            if (nd.part == BodyPart::Hand) nd.offset = nd.offset * (1.f + 0.12f * s);
            if (nd.name == "neck") nd.offset.y *= 1.f + 0.35f * s;           // long, graceful neck
            if (nd.name == "torso" || nd.name == "waist") nd.ellipsoid.x *= 1.f - 0.07f * s;
            if (nd.name.rfind("shoulder", 0) == 0) nd.offset.x *= 1.f - 0.05f * s;
            if (isLimb(nd.part) || nd.part == BodyPart::Neck) nd.radius *= 1.f - 0.10f * s;
            if (nd.name.rfind("cheek", 0) == 0) { // high, sharp cheekbones
                nd.offset.y += 0.012f * hh * s;
                nd.radius *= 1.f + 0.10f * s;
            }
            if (nd.name.rfind("ear", 0) == 0)
                nd.ellipsoid = fuhgl::math::lerp(nd.ellipsoid, Vec3{0.34f, 1.55f, 0.72f}, s);
        }
        scaleLoft(skel, 1.f - 0.10f * s, 1.f - 0.10f * s, 1.f - 0.07f * s, 1.f);
        const int lipU = nodeNamed(skel, "lipUpper");
        for (int sd = 0; sd < 2; ++sd) { // canines protruding over the lower lip
            const float side = sd == 0 ? -1.f : 1.f;
            addBonePart(skel, sd == 0 ? "fangL" : "fangR", lipU,
                        skel.worldPos(lipU) + Vec3{side * 0.055f * hh, -0.030f * hh, 0.012f * hh},
                        0.008f * hh * (0.5f + s), {0.7f, 2.3f, 0.7f});
        }
    }
    skel.finalize();
    const float lowest = skeletonLowest(skel);
    if (std::fabs(lowest) > 1e-4f) { // keep the (possibly elongated) feet on the floor
        skel.nodes[0].offset.y -= lowest;
        skel.finalize();
    }
}

Anatomy modeAnatomy(const Anatomy& an, const HumanModeParams& mp) {
    Anatomy m = an;
    const float s = clamp01(mp.strength);
    if (mp.mode == HumanMode::Normal || s <= 0.f) return m;
    switch (mp.mode) {
        case HumanMode::Robot: // hard machined shell, no fat, no sag, no folds
            m.boneBlendK = an.boneBlendK * (1.f - 0.8f * s);
            m.muscleBlendK = an.muscleBlendK * (1.f - 0.7f * s);
            m.skinBlendK = an.skinBlendK * (1.f - 0.6f * s);
            m.fatThickness = an.fatThickness * (1.f - s);
            m.sagAmp = an.sagAmp * (1.f - 0.9f * s);
            m.detailAmp = an.detailAmp * (1.f - 0.8f * s);
            break;
        case HumanMode::Warrior: // crisper muscle grooves, more folds, less fat
            m.muscleBlendK = an.muscleBlendK * (1.f - 0.35f * s);
            m.detailAmp = an.detailAmp * (1.f + 1.5f * s);
            m.fatThickness = an.fatThickness * (1.f - 0.6f * s);
            m.sagAmp = an.sagAmp * (1.f - 0.3f * s);
            break;
        case HumanMode::Demon: // hard, defined muscles, little fat
            m.muscleBlendK = an.muscleBlendK * (1.f - 0.3f * s);
            m.detailAmp = an.detailAmp * (1.f + 0.6f * s);
            m.fatThickness = an.fatThickness * (1.f - 0.7f * s);
            m.sagAmp = an.sagAmp * (1.f - 0.6f * s);
            break;
        case HumanMode::Vampire: // thin, sinewy, no fat, more tendon detail
            m.muscleBlendK = an.muscleBlendK * (1.f - 0.4f * s);
            m.skinBlendK = an.skinBlendK * (1.f - 0.3f * s);
            m.detailAmp = an.detailAmp * (1.f + 0.8f * s);
            m.fatThickness = an.fatThickness * (1.f - 0.85f * s);
            m.sagAmp = an.sagAmp * (1.f - 0.5f * s);
            break;
        default: break;
    }
    m.seed = an.seed ^ (mp.seed * 0x9E3779B9u);
    return m;
}

HumanLook modeLook(const HumanLook& look, const HumanModeParams& mp) {
    HumanLook m = look;
    const float s = clamp01(mp.strength);
    if (mp.mode == HumanMode::Normal || s <= 0.f) return m;
    switch (mp.mode) {
        case HumanMode::Robot:
            m.plating = s;
            m.hairDensity = 0.f;
            m.facialHair = 0.f;
            m.roughness = lerpF(look.roughness, 0.34f, s); // matte metal
            m.plateColor = fuhgl::math::lerp(look.plateColor, Vec3{0.10f, 0.11f, 0.13f}, s);
            m.seamColor = fuhgl::math::lerp(look.seamColor, Vec3{0.66f, 0.69f, 0.74f}, s);
            m.mechColor = fuhgl::math::lerp(look.mechColor, Vec3{0.28f, 0.30f, 0.34f}, s);
            if (!mp.exposedMechanics) m.mechColor = m.plateColor; // closed shell
            break;
        case HumanMode::Warrior: {
            m.clothing = Clothing::None; // bare anatomy study: no cloth, no shoes
            m.scar = s;
            Hsv h = rgbToHsv(look.skin); // weather-beaten: darker, less saturated
            h.s *= lerpF(1.f, 0.82f, s);
            h.v *= lerpF(1.f, 0.84f, s);
            m.skin = hsvToRgb(h);
            m.lips = fuhgl::math::lerp(look.lips, m.skin * Vec3{0.80f, 0.62f, 0.60f}, 0.6f * s);
            m.roughness = lerpF(look.roughness, 0.88f, s); // leathery
            break;
        }
        case HumanMode::Demon: { // reference: deep red marbled skin, yellow slit eyes, ragged dark shorts
            m.clothing = Clothing::Pants;
            m.waistBand = 0.555f;
            m.hem = 0.345f;
            m.hemJag = 0.035f;
            m.belt = true;
            m.bottom = Vec3{0.02f, 0.018f, 0.018f};
            m.demon = s;
            m.slitPupil = true;
            m.keratinColor = Vec3{0.045f, 0.04f, 0.04f};
            m.wingColor = Vec3{0.04f, 0.006f, 0.008f};
            m.beltColor = Vec3{0.30f, 0.24f, 0.08f};
            m.skin = fuhgl::math::lerp(look.skin, Vec3{0.21f, 0.02f, 0.016f}, s);
            m.lips = fuhgl::math::lerp(look.lips, Vec3{0.08f, 0.01f, 0.01f}, s);
            m.iris = fuhgl::math::lerp(look.iris, Vec3{0.95f, 0.68f, 0.05f}, s);
            m.sclera = fuhgl::math::lerp(look.sclera, Vec3{0.82f, 0.60f, 0.08f}, s);
            m.hairDensity = 0.f;
            m.facialHair = 0.f;
            m.roughness = lerpF(look.roughness, 0.55f, s);
            break;
        }
        case HumanMode::Vampire: {
            m.clothing = Clothing::None;
            m.vein = s;
            Hsv h = rgbToHsv(look.skin); // alabaster: pale, nearly unsaturated
            h.s *= lerpF(1.f, 0.22f, s);
            h.v = lerpF(h.v, 0.94f, s);
            m.skin = hsvToRgb(h);
            m.lips = fuhgl::math::lerp(look.lips, Vec3{0.42f, 0.10f, 0.14f}, s);
            m.hair = fuhgl::math::lerp(look.hair, Vec3{0.06f, 0.05f, 0.05f}, s);
            m.iris = fuhgl::math::lerp(look.iris, Vec3{0.52f, 0.34f, 0.12f}, s); // amber
            m.roughness = lerpF(look.roughness, 0.45f, s); // smooth, waxy skin
            break;
        }
        default: break;
    }
    return m;
}

Gait modeGait(const Gait& gait, const HumanModeParams& mp) {
    Gait g = gait;
    const float s = clamp01(mp.strength);
    if (mp.mode == HumanMode::Normal || s <= 0.f) return g;
    switch (mp.mode) {
        case HumanMode::Robot: // stiff, precise, machine-like
            g.cycleHz = lerpF(gait.cycleHz, gait.cycleHz * 1.15f, s);
            g.strideLength = lerpF(gait.strideLength, gait.strideLength * 1.05f, s);
            g.armSwing = lerpF(gait.armSwing, gait.armSwing * 0.75f, s);
            g.breathAmp = lerpF(gait.breathAmp, gait.breathAmp * 0.25f, s);
            g.limp = 0.f;
            break;
        case HumanMode::Warrior: // heavy, powerful
            g.cycleHz = lerpF(gait.cycleHz, gait.cycleHz * 0.9f, s);
            g.strideLength = lerpF(gait.strideLength, gait.strideLength * 1.2f, s);
            g.liftHeight = lerpF(gait.liftHeight, gait.liftHeight * 1.15f, s);
            g.armSwing = lerpF(gait.armSwing, gait.armSwing * 0.9f, s);
            break;
        case HumanMode::Demon: // heavy, long, swaggering strides
            g.cycleHz = lerpF(gait.cycleHz, gait.cycleHz * 0.88f, s);
            g.strideLength = lerpF(gait.strideLength, gait.strideLength * 1.2f, s);
            g.armSwing = lerpF(gait.armSwing, gait.armSwing * 1.15f, s);
            g.spineWaveAmp = lerpF(gait.spineWaveAmp, gait.spineWaveAmp * 1.6f, s);
            break;
        case HumanMode::Vampire: // long, gliding, barely lifted steps
            g.cycleHz = lerpF(gait.cycleHz, gait.cycleHz * 0.85f, s);
            g.strideLength = lerpF(gait.strideLength, gait.strideLength * 1.3f, s);
            g.liftHeight = lerpF(gait.liftHeight, gait.liftHeight * 0.55f, s);
            g.armSwing = lerpF(gait.armSwing, gait.armSwing * 0.5f, s);
            break;
        default: break;
    }
    return g;
}

// --- per-vertex paint ----------------------------------------------------------------------

void paintHuman(SurfaceMasks& surf, const Skeleton& skel, const HumanBlueprint& bp,
                const HumanLook& look, const Anatomy& an) {
    if (!skel.finalized() || surf.mesh.vertexCount() == 0) return;
    enum Region { Skin, Top, Bottom, Shoes, HairR, EyeR, Ear, Lips, Lid, BoneR, Keratin, Wing };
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
            case BodyPart::Bone: r = BoneR; break;
            default: r = Skin; break;
        }
        if (look.nude && (r == Top || r == Bottom || r == Shoes)) r = Skin;
        if (cl == Clothing::None && r != HairR && r != EyeR && r != BoneR) r = Skin;
        if (nd.name == "earL" || nd.name == "earR" || nd.name.rfind("helix", 0) == 0 || nd.name.rfind("lobe", 0) == 0 ||
            nd.name.rfind("scapha", 0) == 0)
            r = Ear;
        if (nd.name.rfind("lipUpper", 0) == 0 || nd.name.rfind("lipLower", 0) == 0 || nd.name.rfind("lipBow", 0) == 0) r = Lips;
        if (nd.name.rfind("lid", 0) == 0) r = Lid;
        if (nd.name == "head") headNode = i;
        // demon: horns, back spines, claws, tail tip are keratin; wings their own skin
        if (nd.name.rfind("horn", 0) == 0 || nd.name.rfind("dspine", 0) == 0 || nd.name.rfind("claw", 0) == 0 ||
            nd.name.rfind("tailSpade", 0) == 0 || nd.name.rfind("wingClaw", 0) == 0 || nd.name.rfind("hoof", 0) == 0)
            r = Keratin;
        else if (nd.name.rfind("wing", 0) == 0)
            r = Wing;
        if (cl == Clothing::Pants && (r == Top || r == Bottom || r == Shoes)) r = Skin; // by height, below
        region[static_cast<std::size_t>(i)] = r;
    }
    const Vec3 hc = headNode >= 0 ? skel.worldPos(headNode) : Vec3{0.f, bp.stature, 0.f};
    const float hh = bp.headHeight;
    const float H = bp.stature;
    const Noise nz(an.seed ^ 0x51ED270Bu);
    const Noise wnz(an.seed); // the wound mask must match anatomySdf's noise
    const MouthProfile mouth = mouthProfile(bp);
    const Vec3 dirtColor{0.24f, 0.20f, 0.15f};
    // face landmarks (world space; follow zombie posture changes)
    const auto nodePos = [&](const char* nm, const Vec3& fallback) {
        for (int i = 0; i < n; ++i)
            if (skel.nodes[i].name == nm) return skel.worldPos(i);
        return fallback;
    };
    const Vec3 eyeL = nodePos("eyeL", hc), eyeR = nodePos("eyeR", hc);
    const float eyeRad = 0.05f * hh;
    const Vec3 lipU = nodePos("lipUpper", hc + Vec3{0.f, -0.235f, 0.4f} * hh);
    const Vec3 lipL = nodePos("lipLower", hc + Vec3{0.f, -0.28f, 0.4f} * hh);
    const Vec3 nosL = nodePos("nostrilL", hc), nosR = nodePos("nostrilR", hc);
    const float mouthY = 0.5f * (lipU.y + lipL.y);
    // eye line / brow line of the actual skeleton (head-space q.y), for the face paint
    const float eyeQ = (0.5f * (eyeL.y + eyeR.y) - hc.y) / hh;
    const Vec3 browNode = nodePos("browL", hc + Vec3{0.f, 0.07f, 0.4f} * hh);
    const float browQ = (browNode.y - hc.y) / hh;
    // the lower-face paint rules were authored for a mouth line at -0.19 head heights: shift
    // them with the actual mouth line
    const float mouthShift = (mouthY - hc.y) / hh + 0.19f;
    (void)browQ;
    const float adult = fuhgl::math::smoothstep(14.f, 20.f, bp.age);
    const float beard = bp.facialHair * clamp01(look.facialHair);
    const std::vector<Vec3> joints = [&] {
        std::vector<Vec3> j;
        for (int i = 0; i < n; ++i)
            if (look.plating > 0.f && isJointName(skel.nodes[i].name)) j.push_back(skel.worldPos(i));
        return j;
    }();
    WoundShader wounds;
    wounds.init(skel, an);
    const Vec3 kneeL = nodePos("kneeL", Vec3{-0.1f * H, 0.28f * H, 0.f}), kneeR = nodePos("kneeR", Vec3{0.1f * H, 0.28f * H, 0.f});
    const bool pants = cl == Clothing::Pants && !look.nude;

    for (std::uint32_t vi = 0; vi < surf.mesh.vertexCount(); ++vi) {
        float* v = &surf.mesh.vertices[vi * 11];
        const Vec3 p{v[0], v[1], v[2]};
        const int np = nearestPrim(skel, p);
        if (np < 0) continue;
        const Skeleton::Prim& prim = skel.prims()[np];
        // a capsule is the segment of its parent node (e.g. the upper arm belongs to the
        // shoulder), an ellipsoid belongs to its own node
        const int node = (prim.capsule && prim.layer == TissueLayer::Body) ? skel.nodes[prim.node].parent : prim.node;
        int reg = region[static_cast<std::size_t>(std::max(0, node))];
        // Clothing::Pants: legwear between the waist band and a (ragged) hem, by height
        bool beltBand = false;
        if (pants && reg == Skin &&
            (prim.part == BodyPart::Torso || prim.part == BodyPart::LegUpper || prim.part == BodyPart::LegLower ||
             prim.part == BodyPart::Foot)) {
            const Vec3& kn = p.x < 0.f ? kneeL : kneeR;
            const float ang = std::atan2(p.z - kn.z, p.x - kn.x) / kTwoPi + 0.5f;
            const float tri = std::fabs(std::fmod(ang * 7.f + 0.13f * std::sin(p.y * 40.f / H), 1.f) - 0.5f) * 2.f;
            const float hemY = (look.hem - look.hemJag * (1.f - tri) * (0.7f + 0.3f * std::sin(ang * 23.f))) * H;
            const float top = look.waistBand * H;
            if (p.y >= hemY && p.y <= top) {
                reg = Bottom;
                beltBand = look.belt && p.y > top - 0.012f * H;
            }
        }
        const Vec3 q = (p - hc) / hh; // head-local coordinates in head heights
        const float fine = nz.fbm3(p.x * 60.f / H, p.y * 60.f / H, p.z * 60.f / H, 2, Noise::Base::Simplex);
        const float coarse = nz.fbm3(p.x * 8.f / H + 4.f, p.y * 8.f / H, p.z * 8.f / H - 2.f, 3,
                                     Noise::Base::Simplex);
        Vec3 skin = look.skin * (0.95f + 0.08f * fine);
        // A shared feathered scalp boundary. Restrict it to head primitives so
        // long hair never paints the neck, shoulders or other body skin.
        float hairMix = 0.f;
        if (reg == HairR || (reg == Skin && prim.part == BodyPart::Head)) {
            const float margin = scalpMargin(bp, q);
            hairMix = fuhgl::math::smoothstep(-0.035f, 0.025f, margin + 0.012f * fine + 0.008f * coarse);
            if (reg == HairR && skel.nodes[prim.node].name != "hair") hairMix = 1.f;
            hairMix *= look.hairDensity;
        }
        Vec3 col;
        switch (reg) {
            case EyeR: {
                const Vec3 e = skel.worldPos(prim.node);
                const Vec3 dv = fuhgl::math::normalize(p - e);
                const float fw = dv.z; // eyes look along +Z
                // sclera (slightly pink toward the corners), limbus ring, radial iris
                // streaks, darker iris rim, pupil
                const float corner = clamp01((std::fabs(dv.x) - 0.45f) * 2.f);
                col = fuhgl::math::lerp(look.sclera, look.sclera * Vec3{1.f, 0.82f, 0.8f}, 0.5f * corner);
                const float ang = std::atan2(dv.y, dv.x);
                const float streak = 0.85f + 0.3f * (0.5f + 0.5f * std::sin(ang * 38.f + 3.f * fine));
                // Iris diameter is about half the globe diameter. On the
                // spherical eye, a 0.50 radius projects to cos(theta) ~0.866.
                // Keep a narrow limbus and a distinct pupil instead of a
                // huge iris covering nearly all of the visible sclera.
                const float irisT = clamp01((fw - 0.866f) / 0.10f);
                const Vec3 iris = look.iris * streak * lerpF(0.65f, 1.15f, std::sqrt(irisT));
                col = fuhgl::math::lerp(col, look.iris * 0.35f, fuhgl::math::smoothstep(0.850f, 0.866f, fw));
                col = fuhgl::math::lerp(col, iris, fuhgl::math::smoothstep(0.872f, 0.890f, fw));
                if (look.slitPupil) { // vertical slit (demon)
                    const float slit = (1.f - fuhgl::math::smoothstep(0.03f, 0.05f, std::fabs(dv.x))) *
                                       fuhgl::math::smoothstep(0.88f, 0.90f, fw);
                    col = fuhgl::math::lerp(col, Vec3{0.02f, 0.015f, 0.01f}, slit);
                } else {
                    col = fuhgl::math::lerp(col, Vec3{0.02f, 0.02f, 0.02f},
                                            fuhgl::math::smoothstep(0.966f, 0.978f, fw) * (1.f - 0.7f * look.rot));
                }
                break;
            }
            case Keratin: { // dark horn with growth rings
                const float rings = 0.82f + 0.18f * std::sin(p.y * 900.f / H + 2.f * fine);
                col = look.keratinColor * rings * (0.9f + 0.15f * fine);
                break;
            }
            case Wing: { // bones in the body's red, the membrane darker
                const float onBone = 1.f - fuhgl::math::smoothstep(0.001f * H, 0.003f * H, primDistance(prim, p));
                col = fuhgl::math::lerp(look.wingColor * (0.88f + 0.2f * coarse + 0.05f * fine), skin, 0.8f * onBone);
                break;
            }
            case Top: case Bottom: case Shoes: {
                Vec3 c = reg == Top ? look.top : (reg == Bottom ? look.bottom : look.shoes);
                // kids' t-shirts: horizontal stripes; trousers: fine twill grain
                if (reg == Top && cl == Clothing::ShirtShorts)
                    c = fuhgl::math::lerp(c, Vec3{0.95f, 0.95f, 0.93f},
                                          0.7f * fuhgl::math::smoothstep(0.3f, 0.4f, std::sin(p.y * 75.f / H * kTwoPi * 0.1f)));
                if (reg == Shoes && p.y < 0.012f * H) c = Vec3{0.08f, 0.07f, 0.07f}; // sole
                if (beltBand) c = look.beltColor;
                col = c * (0.86f + 0.22f * coarse + 0.06f * fine);
                if (look.dirt > 0.f) {
                    const float dm = fuhgl::math::smoothstep(0.55f - 0.4f * look.dirt, 0.85f - 0.4f * look.dirt,
                                                             0.5f + 0.5f * coarse + 0.3f * (1.f - p.y / H));
                    col = fuhgl::math::lerp(col, dirtColor, 0.6f * dm * clamp01(2.5f * look.dirt)); // little dirt: few stains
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
                const float front = fuhgl::math::smoothstep(0.15f, 0.28f, q.z);
                const float bx = std::fabs(q.x);
                const float mouthX = bx * (0.11f / mouth.halfWidth);
                // (skin vertices around the mouth too: the painted outline, not the nearest
                // prim, decides where the vermilion ends)
                if (reg == Lips || (reg == Skin && std::fabs(p.y - mouthY) < 0.06f * hh && mouthX < 0.12f && front > 0.5f)) {
                    // vermilion only on the lip bodies (distance to the lip prims), darker
                    // toward the mouth line, slightly lighter lower lip, fading at the corners
                    float dl = 1e9f;
                    for (const Skeleton::Prim& lp : skel.prims())
                        if (!lp.carve && lp.node >= 0 && region[static_cast<std::size_t>(lp.node)] == Lips)
                            dl = std::fmin(dl, primDistance(lp, p));
                    // tight to the lip bodies: a wider band painted a pink rim around the mouth
                    // vermilion border: an analytic outline (cupid's bow: two peaks over the
                    // philtrum, a notch in the middle) cut sharply; the prim distance only
                    // limits it to the lip bodies (alone it gave a scalloped edge)
                    const float lipSc = mouth.fullness;
                    const float dyl = (p.y - mouthY) / hh;
                    const float wq = clamp01(1.f - (mouthX / 0.105f) * (mouthX / 0.105f));
                    const float upper = (0.027f * std::sqrt(wq) + 0.005f * std::exp(-((mouthX - 0.016f) / 0.009f) * ((mouthX - 0.016f) / 0.009f)) -
                                         0.004f * std::exp(-(mouthX / 0.006f) * (mouthX / 0.006f))) * lipSc;
                    const float lower = 0.026f * std::sqrt(clamp01(1.f - (mouthX / 0.1f) * (mouthX / 0.1f))) * lipSc;
                    const float edge = dyl >= 0.f ? dyl - upper : -dyl - lower;
                    const float onLip = (1.f - fuhgl::math::smoothstep(-0.002f, 0.002f, edge)) *
                                        (1.f - fuhgl::math::smoothstep(0.012f * hh / 0.23f, 0.016f * hh / 0.23f, dl));
                    const float toLine = std::fabs(p.y - mouthY) / (0.03f * hh);
                    Vec3 lc = look.lips * Vec3{1.f, 0.9f, 0.92f} * lerpF(0.80f, 1.f, clamp01(toLine)); // clearly darker, redder than the skin (reference)
                    if (p.y < mouthY) lc = lc * 1.05f;
                    const float corner = fuhgl::math::smoothstep(0.09f, 0.115f, mouthX);
                    col = fuhgl::math::lerp(col, lc, onLip * (1.f - corner));
                }
                if (reg == Lid) {
                    // lid skin + lash line where the lid meets the eyeball (upper: dark and
                    // thicker for women, lower: faint)
                    const Vec3& e = q.x < 0.f ? eyeL : eyeR;
                    const float dEye = fuhgl::math::length(p - e) - eyeRad;
                    const bool upper = p.y > e.y;
                    const float lash = (1.f - fuhgl::math::smoothstep(0.0f, (upper ? 0.22f : 0.12f) * eyeRad, dEye)) *
                                       (upper ? (bp.sex == Sex::Female ? 1.f : 0.75f) : 0.35f) * clamp01(bp.age / 2.f + 0.3f);
                    col = col * Vec3{0.99f, 0.96f, 0.95f};
                    col = fuhgl::math::lerp(col, look.hair * 0.25f + Vec3{0.02f, 0.02f, 0.02f}, lash);
                }
                if (reg == Skin || reg == Lid) {
                    // mouth line between the lips
                    const float mouthLine = (1.f - fuhgl::math::smoothstep(0.0f, 0.006f * hh / 0.23f, std::fabs(p.y - mouthY))) *
                                            (1.f - fuhgl::math::smoothstep(0.08f, 0.11f, mouthX)) * front;
                    col = col * (1.f - 0.6f * mouthLine);
                    // eyebrows: arched, thick at the inner end, tapering outward
                    const float bt = clamp01((bx - 0.055f) / 0.21f);
                    const float arch = bp.sex == Sex::Male ? 0.028f - 0.012f * bp.puberty : 0.028f + 0.008f * bp.puberty; // straight male, arched female brows
                    const float browY = browQ - 0.007f + arch * std::sin(fuhgl::math::kPi * std::fmin(1.f, bt * 1.15f));
                    const float thick = lerpF(0.016f, 0.008f, bt) * (bp.sex == Sex::Male ? 1.25f : 1.f) * lerpF(0.6f, 1.f, adult);
                    const float browM = (1.f - fuhgl::math::smoothstep(thick * 0.6f, thick, std::fabs(q.y - browY))) *
                                        fuhgl::math::smoothstep(0.045f, 0.06f, bx) * (1.f - fuhgl::math::smoothstep(0.255f, 0.275f, bx)) * front;
                    const float strands = 0.88f + 0.12f * std::sin(q.x * 180.f + q.y * 90.f + 3.f * fine);
                    const Vec3 browCol = fuhgl::math::lerp(look.hair * 0.55f, Vec3{0.16f, 0.11f, 0.08f}, 0.45f);
                    col = fuhgl::math::lerp(col, browCol, 0.82f * browM * strands * (0.35f + 0.65f * clamp01(bp.age / 3.f)) *
                                                          (1.f - look.demon));
                    // cheek blush, soft shade under the eyes, nostril shadow
                    const float cheek = std::exp(-((bx - 0.2f) * (bx - 0.2f) + (q.y - eyeQ + 0.135f) * (q.y - eyeQ + 0.135f)) / 0.006f) *
                                        front * (0.3f + 0.5f * bp.babyFat);
                    col = col * Vec3{1.f, 1.f - 0.12f * cheek, 1.f - 0.10f * cheek};
                    const float under = std::exp(-((bx - 0.165f) * (bx - 0.165f) * 0.4f + (q.y - eyeQ + 0.075f) * (q.y - eyeQ + 0.075f)) / 0.0006f) * front;
                    col = col * (1.f - 0.10f * under * (0.4f + bp.elderly));
                    const float nost = std::fmin(fuhgl::math::length(p - nosL), fuhgl::math::length(p - nosR)) / hh;
                    col = col * (1.f - 0.45f * (1.f - fuhgl::math::smoothstep(0.012f, 0.03f, nost)));
                    // facial hair: stubble shadow or full beard on the lower face + moustache
                    if (beard > 0.f) {
                        const float qyL = q.y - mouthShift;
                        const float lowFace = fuhgl::math::smoothstep(-0.07f, -0.14f, qyL) * fuhgl::math::smoothstep(-0.05f, 0.06f, q.z) *
                                              (1.f - fuhgl::math::smoothstep(-0.44f, -0.38f, q.y));
                        const float sideburn = fuhgl::math::smoothstep(0.24f, 0.3f, bx) * fuhgl::math::smoothstep(0.05f, -0.05f, q.y) *
                                               fuhgl::math::smoothstep(-0.12f, 0.f, q.z);
                        const float tache = (1.f - fuhgl::math::smoothstep(0.09f, 0.12f, bx)) *
                                            fuhgl::math::smoothstep(-0.115f, -0.13f, qyL) * front;
                        const float notLip = 1.f - fuhgl::math::smoothstep(0.85f, 1.f, (1.f - fuhgl::math::smoothstep(0.07f, 0.1f, bx)) *
                                             (1.f - fuhgl::math::smoothstep(0.03f * hh, 0.05f * hh, std::fabs(p.y - mouthY))));
                        const float onHead = fuhgl::math::smoothstep(-0.62f, -0.45f, q.y) * front;
                        const float area = std::fmax(std::fmax(lowFace, sideburn), tache) * notLip * onHead;
                        const float dots = 0.5f + 0.5f * nz.simplex3(p.x * 260.f / H, p.y * 260.f / H, p.z * 260.f / H);
                        const float amt = beard >= 0.99f ? 0.85f + 0.15f * dots : 0.25f + 0.15f * dots;
                        col = fuhgl::math::lerp(col, look.hair * 0.7f, area * amt);
                    }
                    // ageing lines: forehead furrows, crow's feet, nasolabial folds
                    if (bp.elderly > 0.f) {
                        float lines = 0.f;
                        for (float fy : {0.17f, 0.205f, 0.24f})
                            lines += (1.f - fuhgl::math::smoothstep(0.f, 0.005f, std::fabs(q.y - fy - 0.01f * std::sin(q.x * 18.f)))) *
                                     (1.f - fuhgl::math::smoothstep(0.12f, 0.2f, bx));
                        const float crow = (1.f - fuhgl::math::smoothstep(0.f, 0.006f, std::fabs(std::fmod(std::atan2(q.y - eyeQ, bx - 0.24f) * 4.f + 20.f, 1.f) - 0.5f) * 0.05f)) *
                                           (1.f - fuhgl::math::smoothstep(0.03f, 0.07f, fuhgl::math::length(Vec3{bx - 0.25f, q.y - eyeQ, 0.f}))) *
                                           fuhgl::math::smoothstep(0.235f, 0.25f, bx);
                        // nasolabial: line from the nose wing (0.06, -0.1) to the mouth corner (0.11, -0.21)
                        const float qyN = q.y - mouthShift;
                        const float t = clamp01((-0.1f - qyN) / 0.11f);
                        const float nl = (1.f - fuhgl::math::smoothstep(0.f, 0.008f, std::fabs(bx - lerpF(0.065f, 0.115f, t)))) *
                                         fuhgl::math::smoothstep(-0.09f, -0.11f, qyN) * fuhgl::math::smoothstep(-0.24f, -0.21f, qyN);
                        col = col * (1.f - 0.22f * bp.elderly * clamp01(lines + crow + nl) * front);
                    }
                    // age spots on old skin
                    if (bp.elderly > 0.f) {
                        const float w = worley3(p * (40.f / H), an.seed ^ 0x77u);
                        col = col * (1.f - 0.25f * bp.elderly * (1.f - fuhgl::math::smoothstep(0.05f, 0.12f, w)));
                    }
                }
                // scalp under the strands: darker hair color (depth), so gaps read as hair
                col = fuhgl::math::lerp(col, look.hair * ((bp.strandHair ? 0.55f : 0.85f) + 0.3f * fine), hairMix);
                break;
            }
        }
        // robot mode: the armor shell replaces skin, cloth and hair (the eyes stay)
        if (look.plating > 0.f && reg != EyeR) {
            col = robotShell(look, p, H, joints, fine, coarse, true);
            reg = Skin;
        }
        // large open wounds (flesh by depth, fat rim, bruise ring) and exposed bone
        int boneNode = reg == BoneR ? prim.node : (reg == Keratin ? -1 : wounds.boneAt(p));
        if (boneNode >= 0 && region[static_cast<std::size_t>(boneNode)] == Keratin) { // horn base etc.
            col = look.keratinColor * (0.82f + 0.18f * std::sin(p.y * 900.f / H + 2.f * fine)) * (0.9f + 0.15f * fine);
            reg = Keratin;
            boneNode = -1;
        }
        float exposedWeight = 0.f;
        if (boneNode >= 0) {
            exposedWeight = an.tissueSkinK > 0.f && wounds.any() ? 1.f : 0.f;
            col = boneColor(skel, boneNode, p, fine, look.rot > 0.f);
            reg = BoneR;
        } else {
            wounds.shade(p, fine, col, &exposedWeight);
        }
        // zombie overlays on exposed skin + blood everywhere (mouth, hands, clothes)
        const bool skinLike = reg == Skin || reg == Ear || reg == Lid || (reg == HairR && hairMix < 0.5f);
        // warrior mode: pale, long scars over weather-beaten skin
        if (look.scar > 0.f && skinLike) {
            const float warp = nz.fbm3(p.x * 3.f / H + 2.7f, p.y * 3.f / H, p.z * 3.f / H - 1.1f, 3,
                                       Noise::Base::Simplex);
            const float line = 1.f - fuhgl::math::smoothstep(0.f, 0.014f * look.scar, std::fabs(warp));
            const float fade = 0.45f + 0.55f * nz.simplex3(p.x * 1.7f / H - 4.f, p.y * 1.7f / H + 3.f,
                                                           p.z * 1.7f / H);
            col = col * (1.f - 0.18f * line * fade); // healed dent under the scar
            col = fuhgl::math::lerp(col, look.scarColor * (0.9f + 0.2f * fine),
                                    0.8f * line * fade * look.scar);
        }
        // demon mode: marbled skin (darker patches, fine dark veins); hooves on the feet
        if (look.demon > 0.f && skinLike) {
            const float patch = 0.5f + 0.5f * nz.fbm3(p.x * 16.f / H + 7.f, p.y * 16.f / H, p.z * 16.f / H - 3.f, 2,
                                                      Noise::Base::Simplex);
            const float vein = 1.f - fuhgl::math::smoothstep(
                0.f, 0.05f, std::fabs(nz.simplex3(p.x * 45.f / H - 1.f, p.y * 45.f / H, p.z * 45.f / H + 2.f)));
            col = col * (1.f - look.demon * (0.28f * fuhgl::math::smoothstep(0.55f, 0.68f, patch) + 0.18f * vein));
        }
        // vampire mode: blue veins on neck, temples, wrists and backs of the hands
        if (look.vein > 0.f && skinLike) {
            const float cord = 1.f - fuhgl::math::smoothstep(
                0.f, 0.035f, std::fabs(nz.simplex3(p.x * 34.f / H, p.y * 34.f / H, p.z * 34.f / H)));
            float area = 0.f;
            if (prim.part == BodyPart::Neck) area = 1.f;
            if (prim.part == BodyPart::Hand) area = 0.85f;
            area = std::fmax(area, 0.9f * std::exp(-((std::fabs(q.x) - 0.24f) * (std::fabs(q.x) - 0.24f)) / 0.004f) *
                                      fuhgl::math::smoothstep(-0.1f, 0.05f, q.y) *
                                      (1.f - fuhgl::math::smoothstep(0.2f, 0.35f, q.y)));
            col = fuhgl::math::lerp(col, look.veinColor * (0.85f + 0.25f * fine),
                                    0.55f * cord * area * look.vein);
        }
        if (look.rot > 0.f && skinLike) {
            const float r = 0.5f + 0.5f * coarse;
            const float t = 0.66f - 0.3f * look.rot;
            col = fuhgl::math::lerp(col, look.rotColor * (0.8f + 0.3f * fine),
                                    0.8f * look.rot * (1.f - exposedWeight) * fuhgl::math::smoothstep(t, t + 0.1f, r));
            // dark veins
            const float vein = 1.f - fuhgl::math::smoothstep(0.0f, 0.04f, std::fabs(nz.simplex3(p.x * 30.f / H, p.y * 30.f / H, p.z * 30.f / H)));
            col = col * (1.f - 0.35f * look.rot * vein * (1.f - exposedWeight));
        }
        const float wm = woundMask(an, p, wnz);
        if (wm > 0.f && exposedWeight < 1.f) {
            const float deep = fuhgl::math::smoothstep(0.55f, 0.95f, wm);
            col = fuhgl::math::lerp(col, fuhgl::math::lerp(look.woundColor, look.woundColor * 0.3f, deep),
                                    (1.f - exposedWeight) * fuhgl::math::smoothstep(0.05f, 0.4f, wm));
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
