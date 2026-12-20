// Human skin built 1:1 after the "Koerper_Bauanleitung" measurement sheet (human_sheet_data.hpp):
//   1. joints: the rig joints of buildHumanSkeleton sit at the sheet's joint positions;
//   2./3. trunk: the `rumpf_profil` cross sections joined bottom -> top (loft), each a slightly
//      square ellipse (superellipse, exponent 2.3);
//   4. arms and legs: round cross sections from the `glieder` profiles along the bones;
//   5. transitions taken from the sheet's surface views: neck, trapezius slope, breasts,
//      buttocks; hands and feet come from the tissue body (palm, fingers, heel, toes).
// The sheet is an adult man / woman; other bodies scale it: heights through the joints,
// widths/depths/radii by the blueprint's proportions relative to the adult of that sex.
#include <fuhglgraphics/procedural/humangen.hpp>

#include "human_sheet_data.hpp"

#include <cmath>
#include <memory>
#include <string>

namespace fuhglgraphics::procedural {

using fuhgl::math::Vec3;

namespace {

int nodeIndex(const Skeleton& s, const std::string& n) {
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
        if (s.nodes[static_cast<std::size_t>(i)].name == n) return i;
    return -1;
}

float mixF(float a, float b, float w) { return a + (b - a) * w; }

/// @brief Woman -> man blend of the sheet figures (w = 0 woman, 1 man; 0.5 for children).
sheet::Figure mixFigure(float w) {
    const sheet::Figure& a = sheet::kWoman;
    const sheet::Figure& b = sheet::kMan;
    sheet::Figure f = a;
    f.stature = mixF(a.stature, b.stature, w);
    f.headHeight = mixF(a.headHeight, b.headHeight, w);
    f.hip = mixF(a.hip, b.hip, w);
    f.pelvis = mixF(a.pelvis, b.pelvis, w);
    f.waist = mixF(a.waist, b.waist, w);
    f.chest = mixF(a.chest, b.chest, w);
    f.neck = mixF(a.neck, b.neck, w);
    f.shoulder = mixF(a.shoulder, b.shoulder, w);
    // trunk rows: blend in normalised trunk height (hip joint .. neck joint), the sheets
    // sample different heights
    for (int i = 0; i < 12; ++i) {
        const auto& ra = a.trunk[i];
        const auto& rb = b.trunk[i];
        const float ua = (ra.y - a.hip) / (a.neck - a.hip), ub = (rb.y - b.hip) / (b.neck - b.hip);
        const float u = mixF(ua, ub, w);
        f.trunk[i] = {f.hip + u * (f.neck - f.hip), mixF(ra.halfWidth, rb.halfWidth, w), mixF(ra.halfDepth, rb.halfDepth, w),
                      mixF(ra.zMid, rb.zMid, w)};
    }
    const auto mixLimb = [w](sheet::LimbRow* dst, const sheet::LimbRow* la, const sheet::LimbRow* lb) {
        for (int i = 0; i < 9; ++i) dst[i] = {la[i].t, mixF(la[i].radius, lb[i].radius, w), mixF(la[i].dz, lb[i].dz, w)};
    };
    mixLimb(f.upperArm, a.upperArm, b.upperArm);
    mixLimb(f.forearm, a.forearm, b.forearm);
    mixLimb(f.thigh, a.thigh, b.thigh);
    mixLimb(f.shin, a.shin, b.shin);
    return f;
}

} // namespace

void addHumanSheetSkin(Skeleton& skel, const HumanBlueprint& bp) {
    const bool male = bp.sex == Sex::Male;
    const float P = bp.puberty;
    // woman <-> man blend of the sheet figures; the dimorphism trait pushes it past the sheets
    const float w = fuhgl::math::clamp(0.5f + (male ? 0.5f : -0.5f) * P * bp.dimorphism, -0.4f, 1.4f);
    const sheet::Figure F = mixFigure(w);
    const int pelvis = nodeIndex(skel, "pelvis"), waist = nodeIndex(skel, "waist"), torso = nodeIndex(skel, "torso"),
              neck = nodeIndex(skel, "neck"), hipL = nodeIndex(skel, "hipL");
    if (pelvis < 0 || waist < 0 || torso < 0 || neck < 0 || hipL < 0) return;

    // reference: the adult of this sex with neutral traits (same seed: the individual
    // variation cancels), whose proportions the sheet shows
    HumanTraits rt;
    rt.sex = bp.sex;
    rt.ageYears = male ? 30.f : 28.f;
    rt.dimorphism = bp.dimorphism; // its effect is in the sheet blend `w`, not in the ratios below
    const HumanBlueprint ref = deriveHumanBlueprint(rt, bp.seed);
    const float H = bp.stature, s = H / F.stature;
    const auto rel = [&](float ours, float refv) { return (ours / H) / std::fmax(1e-6f, refv / ref.stature); };
    const float hipW = rel(bp.hipWidth, ref.hipWidth), hipD = rel(bp.hipDepth, ref.hipDepth);
    const float waW = rel(bp.waistWidth, ref.waistWidth), waD = rel(bp.waistDepth, ref.waistDepth);
    const float chW = rel(bp.chestWidth, ref.chestWidth), chD = rel(bp.chestDepth, ref.chestDepth);
    const float nkR = rel(bp.neckR, ref.neckR);

    auto loft = std::make_shared<LoftSkin>();
    // heights: piecewise linear through the joints (sheet -> ours)
    const float ry[5] = {F.hip, F.pelvis, F.waist, F.chest, F.neck};
    const float oy[5] = {skel.worldPos(hipL).y, skel.worldPos(pelvis).y, skel.worldPos(waist).y, skel.worldPos(torso).y,
                         skel.worldPos(neck).y};
    const auto mapY = [&](float y) {
        if (y <= ry[0]) return oy[0] + (y - ry[0]) * s;
        for (int i = 0; i < 4; ++i)
            if (y <= ry[i + 1]) return oy[i] + (y - ry[i]) * (oy[i + 1] - oy[i]) / std::fmax(1e-6f, ry[i + 1] - ry[i]);
        return oy[4] + (y - ry[4]) * s;
    };
    // width / depth ratio by trunk region (pelvis, waist, chest, neck)
    const auto ratio = [&](float y, bool depth) {
        const float lv[4] = {depth ? hipD : hipW, depth ? waD : waW, depth ? chD : chW, nkR};
        const float ly[4] = {F.pelvis, F.waist, F.chest, F.neck};
        if (y <= ly[0]) return lv[0];
        for (int i = 0; i < 3; ++i)
            if (y <= ly[i + 1]) return mixF(lv[i], lv[i + 1], (y - ly[i]) / (ly[i + 1] - ly[i]));
        return lv[3];
    };
    for (const auto& r : F.trunk)
        loft->trunk.push_back({mapY(r.y), r.halfWidth * s * ratio(r.y, false), r.halfDepth * s * ratio(r.y, true), r.zMid * s});
    // neck above the last row (sheet surface views: the neck below the jaw, ~0.05 m above the
    // neck joint), continued into the head
    const float nk = F.neck;
    const float nhw = mixF(0.050f, 0.059f, w), nhd = mixF(0.049f, 0.057f, w);
    loft->trunk.push_back({mapY(nk + 0.05f), nhw * s * nkR, nhd * s * nkR, -0.011f * s});
    loft->trunk.push_back({mapY(nk + 0.09f), 0.92f * nhw * s * nkR, 0.95f * nhd * s * nkR, -0.004f * s});
    // tapers off inside the head (a flat top showed behind the jaw)
    loft->trunk.push_back({mapY(nk + 0.13f), 0.55f * nhw * s * nkR, 0.55f * nhd * s * nkR, 0.f});
    loft->exponent = 2.3f;
    const int sp[4] = {pelvis, waist, torso, neck};
    for (int i = 0; i < 4; ++i) {
        loft->spine[i] = sp[i];
        loft->spineRest[i] = skel.worldPos(sp[i]);
    }
    // limbs: tubes from the `glieder` radius profiles along the joints
    const auto tube = [&](const char* a, const char* b, const sheet::LimbRow* rows, float rs) {
        LoftSkin::Tube t;
        t.a = nodeIndex(skel, a);
        t.b = nodeIndex(skel, b);
        if (t.a < 0 || t.b < 0) return;
        for (int i = 0; i < 9; ++i) {
            t.r[i] = rows[i].radius * s * rs;
            t.dz[i] = rows[i].dz * s;
        }
        loft->tubes.push_back(t);
    };
    const float uaR = rel(bp.upperArmR, ref.upperArmR), faR = rel(bp.forearmR, ref.forearmR);
    const float thR = rel(bp.thighR, ref.thighR), shR = rel(bp.kneeR, ref.kneeR);
    for (const char* S : {"L", "R"}) {
        const std::string sf(S);
        tube(("shoulder" + sf).c_str(), ("elbow" + sf).c_str(), F.upperArm, uaR);
        tube(("elbow" + sf).c_str(), ("wrist" + sf).c_str(), F.forearm, faR);
        tube(("hip" + sf).c_str(), ("knee" + sf).c_str(), F.thigh, thR);
        tube(("knee" + sf).c_str(), ("ankle" + sf).c_str(), F.shin, shR);
    }
    loft->blendK = 0.02f * H;
    loft->shapeK = 0.03f * H;
    loft->endK = 0.008f * H;

    // transitions from the surface views (TissueLayer::Skin, riding on their joints)
    const auto shape = [&](const std::string& name, int j, const Vec3& wpos, float r, const Vec3& ell, BodyPart part,
                           float blend = 1.f) {
        const int i = skel.addNode(name, j, wpos - skel.worldPos(j), r, ell, part, blend);
        SkeletonNode& nd = skel.nodes[static_cast<std::size_t>(i)];
        nd.linkToParent = false;
        nd.structural = true;
        nd.layer = TissueLayer::Skin;
        nd.skinJoint = j;
        return i;
    };
    const Vec3 C = skel.worldPos(torso), N = skel.worldPos(neck);
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const std::string S = sd == 0 ? "L" : "R";
        const int sh = nodeIndex(skel, "shoulder" + S), hp = nodeIndex(skel, "hip" + S);
        if (sh < 0 || hp < 0) continue;
        const Vec3 SH = skel.worldPos(sh), HP = skel.worldPos(hp);
        // trapezius slope neck -> shoulder (sheet front view: 0.10 m half width at the neck joint);
        // large flat capsule mostly inside the trunk: meets it at a shallow angle, no crease
        const Vec3 a{sx * 0.03f * s, N.y - 0.012f * s, N.z - 0.022f * s};
        const Vec3 b{SH.x - sx * 0.045f * s, SH.y - 0.004f * s, SH.z - 0.012f * s};
        const int ia = shape("sheetTrap" + S + "_o", torso, a, 0.05f * s * chW, {1.f, 1.f, 0.8f}, BodyPart::Torso);
        const int ib = shape("sheetTrap" + S + "_i", torso, b, 0.054f * s * chW, {1.f, 1.f, 0.8f}, BodyPart::Torso);
        skel.nodes[static_cast<std::size_t>(ib)].linkTo = ia;
        // buttocks (side view: up to 4 cm behind the thighs below the hip row)
        const float gl = mixF(1.f, 0.95f, w) * hipD;
        shape("sheetGlute" + S, nodeIndex(skel, "pelvis"),
              Vec3{sx * 0.072f * s * hipW, HP.y - mixF(0.068f, 0.07f, w) * s, HP.z - 0.055f * s}, 0.068f * s * gl,
              {1.05f, 1.f, 0.95f}, BodyPart::Torso);
        // breasts (woman: chest cross section 0.117 m forward at 0.078 m off centre)
        if (bp.breast > 0.05f) {
            const float bs = std::cbrt(std::fmax(0.05f, bp.breast) / std::fmax(0.05f, ref.breast > 0.05f ? ref.breast : 0.6f));
            shape("sheetBreast" + S, torso, Vec3{sx * 0.08f * s * chW, C.y - 0.022f * s, C.z + 0.072f * s * chD},
                  0.05f * s * bs, {1.f, 1.f, 0.9f}, BodyPart::Torso);
        }
    }
    skel.loft = loft;
    skel.finalize();
}

void addHumanPants(Skeleton& skel, float stature, float waistBand, float hem, float loose) {
    if (!skel.finalized()) skel.finalize();
    const float H = stature;
    for (const char* S : {"L", "R"}) {
        const std::string sf(S);
        const int hp = nodeIndex(skel, "hip" + sf), kn = nodeIndex(skel, "knee" + sf), an = nodeIndex(skel, "ankle" + sf);
        if (hp < 0 || kn < 0 || an < 0) continue;
        // widest thigh section of the lofted skin (else the blueprint thigh radius)
        float rThigh = 0.085f * H, rCalf = 0.055f * H;
        if (skel.loft)
            for (const LoftSkin::Tube& t : skel.loft->tubes) {
                if (t.a != hp && t.a != kn) continue;
                float m = 0.f;
                for (float r : t.r) m = std::fmax(m, r);
                (t.a == hp ? rThigh : rCalf) = m;
            }
        const Vec3 HP = skel.worldPos(hp), KN = skel.worldPos(kn), AN = skel.worldPos(an);
        const float yTop = std::fmin(waistBand * H - 0.04f * H, HP.y + 0.03f * H), yHem = hem * H;
        // a straight, loose tube per leg along the bones, down to the hem
        const auto along = [&](float y) {
            if (y >= KN.y) return HP + (KN - HP) * ((HP.y - y) / std::fmax(1e-4f, HP.y - KN.y));
            return KN + (AN - KN) * ((KN.y - y) / std::fmax(1e-4f, KN.y - AN.y));
        };
        const auto shape = [&](const std::string& name, int j, const Vec3& at, float r) {
            // small blend factor: the two legs must not web into a skirt
            const int i = skel.addNode(name, j, at - skel.worldPos(j), r, {1.f, 1.f, 1.f}, BodyPart::LegUpper, 0.3f);
            SkeletonNode& nd = skel.nodes[static_cast<std::size_t>(i)];
            nd.linkToParent = false;
            nd.structural = true;
            nd.layer = TissueLayer::Skin;
            nd.skinJoint = j;
            return i;
        };
        const float rTop = loose * rThigh;
        const float rHem = yHem < KN.y ? loose * 1.05f * rCalf : loose * 0.92f * rThigh;
        const Vec3 top = along(yTop) + Vec3{0.f, 0.f, -0.01f * H};
        const Vec3 bottom = along(yHem + 0.25f * rHem);
        if (yHem < KN.y) { // past the knee: a thigh and a shin piece, each on its own joint
            const Vec3 mid = along(KN.y);
            const int a = shape("pants" + sf + "0", hp, top, rTop);
            const float rKnee = loose * 0.75f * rThigh;
            const int b = shape("pants" + sf + "1", hp, mid, rKnee);
            skel.nodes[static_cast<std::size_t>(b)].linkTo = a;
            const int c = shape("pants" + sf + "2", kn, mid, rKnee);
            const int d = shape("pants" + sf + "3", kn, bottom, rHem);
            skel.nodes[static_cast<std::size_t>(d)].linkTo = c;
        } else {
            const int a = shape("pants" + sf + "0", hp, top, rTop);
            const int b = shape("pants" + sf + "1", hp, bottom, rHem);
            skel.nodes[static_cast<std::size_t>(b)].linkTo = a;
        }
    }
    skel.finalize();
}

} // namespace fuhglgraphics::procedural
