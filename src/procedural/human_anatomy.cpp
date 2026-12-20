// Human body modelled from the skeleton outward: bones -> muscles -> fat -> skin.
//
// Stage 1 (skeleton, TissueLayer::Skeletal): vertebral column on an S-curve, 10 rib pairs with
// sternum, clavicles, scapulae, pelvis (iliac wings, sacrum, pubis, ischium), femur (head,
// neck, trochanter, shaft, condyles), patella, tibia, fibula, malleoli, tarsals/metatarsals,
// humerus (head, shaft, epicondyles), radius, ulna, carpals/metacarpals/fingers, skull with
// maxilla, zygomatic arches and mandible. Proportions come from the blueprint (7.5-heads
// canon; female pelvis wider, shoulders narrower).
// Stage 2 (muscles, TissueLayer::Muscle): fusiform bellies from origin to insertion; each
// end node hangs on its own joint, so the belly stretches/shortens with the pose.
// Stage 3 (skin): the anatomy SDF wraps the muscles, subcutaneous bones and fat pads
// (TissueLayer::Fat) in a smooth hull; Anatomy::view shows the skeleton or the ecorche.

#include <fuhglgraphics/procedural/humangen.hpp>

#include "creature_internal.hpp"

#include <cmath>
#include <string>

namespace fuhglgraphics::procedural {

using fuhgl::math::Vec3;
using namespace detail;

namespace {

/// @brief Builder of tissue nodes on a finalized human skeleton.
struct Tissue {
    Skeleton& s;
    float H;

    int find(const std::string& n) const {
        for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
            if (s.nodes[static_cast<std::size_t>(i)].name == n) return i;
        return -1;
    }
    Vec3 P(int j) const { return s.worldPos(j); }

    /// @brief Standalone tissue ellipsoid on joint `j` at world position `w`.
    int blob(const std::string& name, int j, const Vec3& w, float r, const Vec3& ell, BodyPart part,
             TissueLayer layer, int skinJ, float blend = 1.f) {
        const int i = s.addNode(name, j, w - P(j), r, ell, part, blend);
        SkeletonNode& nd = s.nodes[static_cast<std::size_t>(i)];
        nd.linkToParent = false;
        nd.structural = true;
        nd.layer = layer;
        nd.skinJoint = skinJ;
        return i;
    }
    /// @brief Tissue capsule from `a` (hanging on joint ja) to `b` (on joint jb): belly radius
    /// r at the middle (rb at the b end, default r), `tendon` x radius at both ends.
    int seg(const std::string& name, int ja, const Vec3& a, int jb, const Vec3& b, float r, float tendon,
            BodyPart part, TissueLayer layer, int skinJ, float blend = 1.f, float rb = -1.f) {
        const int ia = blob(name + "_o", ja, a, r, {1.f, 1.f, 1.f}, part, layer, skinJ, blend);
        const int ib = blob(name + "_i", jb, b, rb > 0.f ? rb : r, {1.f, 1.f, 1.f}, part, layer, skinJ, blend);
        s.nodes[static_cast<std::size_t>(ib)].linkTo = ia;
        s.nodes[static_cast<std::size_t>(ib)].tendon = tendon;
        s.nodes[static_cast<std::size_t>(ia)].tendon = tendon;
        return ib;
    }
    /// @brief Chain of capsules through `pts` (all on joint j).
    void chain(const std::string& name, int j, const std::vector<Vec3>& pts, float r, BodyPart part, TissueLayer layer,
               int skinJ, float blend = 1.f) {
        int prev = -1;
        for (std::size_t k = 0; k < pts.size(); ++k) {
            const int i = blob(name + std::to_string(k), j, pts[k], r, {1.f, 1.f, 1.f}, part, layer, skinJ, blend);
            if (prev >= 0) s.nodes[static_cast<std::size_t>(i)].linkTo = prev;
            prev = i;
        }
    }
};

/// @brief Orthonormal limb frame along a -> b: d (along), f (forward, +Z projected), l
/// (outward, away from the body midline on side sx).
struct Frame {
    Vec3 a, b, d, f, l;
    float len = 1.f;
    Frame(const Vec3& a_, const Vec3& b_, float sx) : a(a_), b(b_) {
        const Vec3 ab = b - a;
        len = std::fmax(1e-6f, fuhgl::math::length(ab));
        d = ab / len;
        Vec3 fw = Vec3{0.f, 0.f, 1.f} - d * d.z;
        if (fuhgl::math::length(fw) < 1e-4f) fw = Vec3{0.f, 1.f, 0.f} - d * d.y;
        f = fuhgl::math::normalize(fw);
        l = fuhgl::math::normalize(fuhgl::math::cross(d, f));
        if (l.x * sx < 0.f) l = l * -1.f;
    }
    /// @brief Point at fraction t along the bone, `fwd` forward, `out` outward.
    Vec3 at(float t, float fwd, float out) const { return a + d * (len * t) + f * fwd + l * out; }
};

Vec3 catmull(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3, float t) {
    const float t2 = t * t, t3 = t2 * t;
    return (p1 * 2.f + (p2 - p0) * t + (p0 * 2.f - p1 * 5.f + p2 * 4.f - p3) * t2 + (p1 * 3.f - p0 - p2 * 3.f + p3) * t3) * 0.5f;
}

} // namespace

void addHumanAnatomy(Skeleton& skel, const HumanBlueprint& bp) {
    if (!skel.finalized()) skel.finalize();
    Tissue T{skel, bp.stature};
    const float H = bp.stature;
    const float hh = bp.headHeight;
    const bool male = bp.sex == Sex::Male;
    const float P = bp.puberty * bp.dimorphism; // only sex-specific terms use P here
    const float mus = (0.86f + 0.28f * bp.muscle) * (1.f + (male ? 0.06f : -0.14f) * P);
    const float fat = bp.fat;
    const int torso = T.find("torso"), waist = T.find("waist"), pelvis = T.find("pelvis"), neck = T.find("neck");
    const int head = T.find("head");
    const int jawHinge = T.find("jawHinge");
    const int jaw = jawHinge >= 0 ? jawHinge : head;
    if (torso < 0 || waist < 0 || pelvis < 0 || neck < 0 || head < 0) return;
    // anatomical anchors of chest, waist and pelvis (the rig joints sit at the measurement
    // sheet ratios 0.716 / 0.348 / 0.036 of the trunk; the bones keep their places)
    const float tl = bp.trunkLength;
    const Vec3 C = T.P(torso) - Vec3{0.f, 0.036f * tl, 0.f}, W = T.P(waist) + Vec3{0.f, 0.052f * tl, 0.f},
               Pv = T.P(pelvis) + Vec3{0.f, 0.084f * tl, -0.003f * bp.stature};
    const Vec3 hc = T.P(head) - Vec3{0.f, 0.07f * hh, -0.02f * hh}; // head frame center
    const float chW = bp.chestWidth, chD = bp.chestDepth, waW = bp.waistWidth, waD = bp.waistDepth;
    const float hiW = bp.hipWidth, hiD = bp.hipDepth;
    const float zF = C.z + 0.5f * chD, zB = C.z - 0.5f * chD;
    const int shoulderL = T.find("shoulderL"), shoulderR = T.find("shoulderR");
    const float yS = shoulderL >= 0 ? T.P(shoulderL).y + 0.025f * H : C.y + 0.2f * bp.trunkLength;
    constexpr auto Sk = TissueLayer::Skeletal;      // subcutaneous bone (shows through the skin)
    constexpr auto Dp = TissueLayer::DeepBone;      // bone under the muscles
    constexpr auto Mu = TissueLayer::Muscle;
    constexpr auto Ft = TissueLayer::Fat;

    // the torso / limb joints keep their rig role, the anatomy replaces their blobs
    for (const char* nm : {"torso", "waist", "pelvis", "gluteL", "gluteR", "neck", "neckTop", "shoulderL", "shoulderR",
                           "elbowL", "elbowR", "hipL", "hipR", "kneeL", "kneeR", "wristL", "wristR", "handL", "handR", "toeL", "toeR", "heelL", "heelR", "ankleL", "ankleR"}) {
        const int j = T.find(nm);
        if (j >= 0) skel.nodes[static_cast<std::size_t>(j)].noGeometry = true;
    }
    for (const char* nm : {"breastL", "breastR", "belly"}) { // soft tissue -> fat layer
        const int j = T.find(nm);
        if (j >= 0) {
            SkeletonNode& nd = skel.nodes[static_cast<std::size_t>(j)];
            if (nm[0] == 'b' && nm[1] == 'r') { // breasts sit on the pectorals, not inside them
                nd.offset.z += 0.012f * H;
                nd.offset.y -= 0.01f * H;
                nd.radius *= 1.08f;
            }
            nd.layer = Ft;
            nd.linkToParent = false;
            nd.structural = true;
            nd.skinJoint = torso;
        }
    }

    // ===== Stage 1: skeleton =====================================================================
    // vertebral column: S-curve sacrum -> lumbar lordosis -> thoracic kyphosis -> cervical
    const Vec3 sacrum{0.f, Pv.y - 0.01f * H, Pv.z - 0.4f * hiD};
    const Vec3 lumbar{0.f, W.y, W.z - 0.22f * waD};
    const Vec3 thor{0.f, C.y, C.z - 0.4f * chD};
    // C7 a little behind the neck centre (at the chest back it stood out as a hump at the
    // nape: sheet back of the neck base z -0.07 m)
    const Vec3 c7{0.f, yS + 0.012f * H, T.P(neck).z - 0.002f * H};
    const Vec3 atlas = hc + Vec3{0.f, -0.3f, -0.12f} * hh;
    const Vec3 ctl[7] = {sacrum - Vec3{0.f, 0.03f * H, 0.f}, sacrum, lumbar, thor, c7, atlas, atlas + Vec3{0.f, 0.05f * H, 0.f}};
    std::vector<Vec3> spine;
    for (int k = 0; k <= 48; ++k) { // dense samples, then 24 vertebrae spaced by arc length
        const float u = 4.f * static_cast<float>(k) / 48.f;
        const int seg = std::min(3, static_cast<int>(u));
        spine.push_back(catmull(ctl[seg], ctl[seg + 1], ctl[seg + 2], ctl[seg + 3], u - static_cast<float>(seg)));
    }
    std::vector<float> arc(spine.size(), 0.f);
    for (std::size_t k = 1; k < spine.size(); ++k) arc[k] = arc[k - 1] + fuhgl::math::length(spine[k] - spine[k - 1]);
    std::vector<Vec3> vert;
    for (int v = 0; v < 24; ++v) {
        const float target = arc.back() * (static_cast<float>(v) + 0.5f) / 24.f;
        std::size_t k = 1;
        while (k + 1 < arc.size() && arc[k] < target) ++k;
        const float t = (target - arc[k - 1]) / std::fmax(1e-6f, arc[k] - arc[k - 1]);
        vert.push_back(spine[k - 1] + (spine[k] - spine[k - 1]) * t);
    }
    for (int v = 0; v < 24; ++v) { // 0..4 lumbar, 5..16 thoracic, 17..23 cervical
        const bool lum = v < 5, cerv = v >= 17;
        const int j = lum ? (v < 2 ? pelvis : waist) : (cerv ? neck : torso);
        const float r = (lum ? 0.0125f : cerv ? 0.0075f : 0.0095f) * H;
        T.blob("vertebra" + std::to_string(v), j, vert[static_cast<std::size_t>(v)], r, {1.35f, 0.62f, 1.f},
               lum ? BodyPart::Torso : cerv ? BodyPart::Neck : BodyPart::Torso, Dp, j);
        // spinous process: back and slightly down
        T.blob("spinous" + std::to_string(v), j, vert[static_cast<std::size_t>(v)] + Vec3{0.f, -0.006f * H, -(cerv ? 0.014f : 0.022f) * H},
               (cerv ? 0.0045f : 0.006f) * H, {0.5f, 0.8f, 1.6f}, BodyPart::Torso,
               cerv ? Sk : Dp, j); // nape: subcutaneous; trunk: in the erector groove
    }
    // sacrum: a wedge between the iliac wings (broad at the lumbar end, tapering to the coccyx)
    T.seg("sacrum", pelvis, sacrum + Vec3{0.f, 0.035f * H, 0.004f * H}, pelvis, sacrum - Vec3{0.f, 0.045f * H, -0.012f * H},
          0.016f * H, 1.f, BodyPart::Torso, Dp, pelvis, 1.f, 0.007f * H);
    const float zCore = C.z + 0.44f * chD * 0.95f; // front of the chest core
    const Vec3 sternTop{0.f, yS - 0.022f * H, zCore - 0.02f * H}; // the cage slopes back toward the neck
    const Vec3 sternLow{0.f, C.y - 0.09f * H, zCore - 0.002f * H};
    T.seg("sternum", torso, sternTop, torso, sternLow, 0.011f * H, 0.85f, BodyPart::Torso, Dp, torso);
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const std::string S = sd == 0 ? "L" : "R";
        const int sh = T.find("shoulder" + S), el = T.find("elbow" + S), wr = T.find("wrist" + S), hd = T.find("hand" + S);
        const int hp = T.find("hip" + S), kn = T.find("knee" + S), an = T.find("ankle" + S), toe = T.find("toe" + S);
        const int heel = T.find("heel" + S);
        if (sh < 0 || el < 0 || wr < 0 || hp < 0 || kn < 0 || an < 0) continue;
        const Vec3 SH = T.P(sh), EL = T.P(el), WR = T.P(wr), HP = T.P(hp), KN = T.P(kn), AN = T.P(an);
        // ribs: 10 arcs from the vertebrae around to the costal cartilage near the sternum
        for (int r = 0; r < 10; ++r) {
            const float u = static_cast<float>(r) / 9.f;
            const float y = yS - 0.03f * H - u * (yS - W.y - 0.03f * H) * 0.78f;
            const float shape = 0.62f + 0.38f * std::sin(fuhgl::math::kPi * fuhgl::math::clamp(0.15f + 0.8f * u, 0.f, 1.f));
            // women: a more conical cage, the lower ribs narrower (narrow waist above the pelvis)
            const float rx = 0.5f * chW * 0.82f * shape * (1.f - (male ? 0.f : 0.16f * P) * u), rz = 0.5f * chD * 0.8f * (0.82f + 0.18f * shape);
            std::vector<Vec3> pts;
            for (float th : {-100.f, -55.f, -10.f, 35.f, 72.f}) {
                const float a = th * fuhgl::math::kPi / 180.f;
                const float drop = 0.065f * H * fuhgl::math::smoothstep(-100.f, 72.f, th); // ribs fall toward the front
                pts.push_back(Vec3{sx * rx * std::cos(a), y - drop, C.z + rz * std::sin(a)});
            }
            T.chain("rib" + std::to_string(r) + S + "_", torso, pts, 0.0042f * H, BodyPart::Torso, Dp, torso);
        }
        // clavicle (gentle S) and scapula with its spine on the back
        const Vec3 acrom = SH + Vec3{sx * 0.004f * H, 0.012f * H, -0.004f * H}; // ~2 cm above the joint centre
        T.chain("clavicle" + S + "_", torso, {Vec3{sx * 0.02f * H, yS - 0.016f * H, zF - 0.035f * H},
                                               Vec3{sx * 0.6f * std::fabs(acrom.x), yS - 0.004f * H, zF - 0.045f * H}, acrom},
                0.0048f * H, BodyPart::Torso, Sk, torso);
        // scapula: a small triangular plate lying on the back ribs (medial border, inferior angle)
        // instead of a big disc beside the cage
        {
            const float scX = sx * 0.5f * chW * 0.6f;
            T.blob("scapula" + S, torso, Vec3{scX, yS - 0.08f * H, zB + 0.016f * H}, 0.034f * H, {0.65f, 1.25f, 0.12f},
                   BodyPart::Torso, Dp, torso);
            T.seg("scapMedial" + S, torso, Vec3{sx * 0.5f * chW * 0.5f, yS - 0.03f * H, zB + 0.02f * H}, torso,
                  Vec3{sx * 0.5f * chW * 0.62f, yS - 0.115f * H, zB + 0.02f * H}, 0.0035f * H, 1.f, BodyPart::Torso, Dp, torso);
        }
        T.seg("scapSpine" + S, torso, Vec3{sx * 0.5f * chW * 0.5f, yS - 0.05f * H, zB + 0.02f * H}, torso,
              acrom - Vec3{0.f, 0.f, 0.01f * H}, 0.0055f * H, 1.f, BodyPart::Torso, Dp, torso);
        // pelvis as one closed ring: sacrum between the iliac wings (posterior spine -> crest ->
        // ASIS), the ilium body running down to the hip socket, pubis to the symphysis in front,
        // ischium to the sitting bone behind
        {
            const Vec3 asisB = HP + Vec3{sx * 0.022f * H, 0.075f * H, 0.035f * H};
            const float crestY = Pv.y + (0.012f - (male ? 0.f : 0.012f * P)) * H;
            const Vec3 psis{sx * 0.03f * H, Pv.y + 0.012f * H, Pv.z - 0.4f * hiD};
            const Vec3 crest{sx * 0.4f * hiW, crestY + 0.012f * H, Pv.z - 0.1f * hiD};
            T.chain("iliacCrest" + S + "_", pelvis, {psis, crest, asisB}, 0.0085f * H, BodyPart::Torso, Dp, pelvis);
            T.blob("ilium" + S, pelvis, Vec3{sx * 0.34f * hiW, crestY - 0.012f * H, Pv.z - 0.1f * hiD}, 0.04f * H,
                   {0.4f, 0.8f, 1.1f}, BodyPart::Torso, Dp, pelvis); // thin wing between crest and socket
            T.seg("iliumBody" + S, pelvis, asisB - Vec3{0.f, 0.012f * H, 0.f}, hp, HP + Vec3{0.f, 0.004f * H, 0.f}, 0.012f * H, 1.f,
                  BodyPart::Torso, Dp, pelvis);
            T.seg("iliumMid" + S, pelvis, crest - Vec3{0.f, 0.006f * H, 0.f}, hp, HP + Vec3{sx * 0.004f * H, 0.01f * H, 0.f}, 0.009f * H,
                  1.f, BodyPart::Torso, Dp, pelvis);
            T.seg("sacroiliac" + S, pelvis, sacrum + Vec3{0.f, 0.035f * H, 0.004f * H}, pelvis, psis, 0.008f * H, 1.f,
                  BodyPart::Torso, Dp, pelvis);
            T.seg("iliumBack" + S, pelvis, psis, hp, HP + Vec3{0.f, 0.004f * H, -0.006f * H}, 0.009f * H, 1.f, BodyPart::Torso, Dp,
                  pelvis);
            T.seg("pubis" + S, pelvis, HP + Vec3{-sx * 0.004f * H, -0.006f * H, 0.012f * H}, pelvis,
                  Vec3{sx * 0.008f * H, Pv.y - 0.07f * H, Pv.z + 0.36f * hiD}, 0.0095f * H, 1.f, BodyPart::Torso, Dp, pelvis);
            T.seg("ischium" + S, pelvis, HP + Vec3{-sx * 0.004f * H, -0.008f * H, -0.012f * H}, pelvis,
                  Vec3{sx * 0.05f * H, Pv.y - 0.09f * H, Pv.z - 0.05f * H}, 0.011f * H, 1.f, BodyPart::Torso, Dp, pelvis);
            T.blob("ischialTuber" + S, pelvis, Vec3{sx * 0.05f * H, Pv.y - 0.09f * H, Pv.z - 0.05f * H}, 0.014f * H, {1.f, 1.2f, 1.f},
                   BodyPart::Torso, Dp, pelvis);
        }
        // femur
        const Frame th(HP, KN, sx);
        const Vec3 troch = HP + th.l * (0.045f * H) - Vec3{0.f, 0.015f * H, 0.f};
        T.blob("femurHead" + S, hp, HP, 0.014f * H, {1.f, 1.f, 1.f}, BodyPart::LegUpper, Dp, hp);
        T.seg("femurNeck" + S, hp, HP, hp, troch, 0.0095f * H, 1.f, BodyPart::LegUpper, Dp, hp);
        T.blob("trochanter" + S, hp, troch, 0.017f * H, {1.f, 1.2f, 1.f}, BodyPart::LegUpper, Dp, hp);
        T.seg("femur" + S, hp, troch - Vec3{0.f, 0.02f * H, 0.f} - th.l * (0.01f * H), hp, KN + Vec3{0.f, 0.02f * H, -0.004f * H},
              0.0125f * H, 1.f, BodyPart::LegUpper, Dp, hp);
        T.blob("condyles" + S, hp, KN + Vec3{0.f, 0.01f * H, -0.004f * H}, 0.021f * H, {1.2f, 0.8f, 1.f}, BodyPart::LegUpper, Dp, hp);
        T.blob("patella" + S, kn, KN + Vec3{0.f, 0.008f * H, 0.022f * H}, 0.012f * H, {1.f, 1.2f, 0.6f}, BodyPart::LegLower, Sk, kn);
        // tibia (front edge subcutaneous), fibula, malleoli
        const Frame sh2(KN, AN, sx);
        T.blob("tibiaPlateau" + S, kn, KN - Vec3{0.f, 0.014f * H, 0.f}, 0.02f * H, {1.2f, 0.7f, 1.f}, BodyPart::LegLower, Dp, kn);
        T.seg("tibia" + S, kn, sh2.at(0.08f, 0.003f * H, 0.f), kn, sh2.at(0.93f, 0.f, -0.004f * H), 0.0105f * H, 1.f,
              BodyPart::LegLower, Sk, kn);
        T.seg("fibula" + S, kn, sh2.at(0.06f, -0.008f * H, 0.013f * H), kn, sh2.at(0.97f, -0.004f * H, 0.012f * H),
              0.0048f * H, 1.f, BodyPart::LegLower, Dp, kn);
        T.blob("malleolusM" + S, an, AN + Vec3{-sx * 0.011f * H, 0.004f * H, 0.f}, 0.0085f * H, {0.8f, 1.f, 1.f}, BodyPart::Foot, Sk, an);
        T.blob("malleolusL" + S, an, AN + Vec3{sx * 0.012f * H, -0.002f * H, -0.004f * H}, 0.008f * H, {0.8f, 1.1f, 1.f},
               BodyPart::Foot, Sk, an);
        // foot: talus, calcaneus, metatarsals
        if (toe >= 0 && heel >= 0) {
            const Vec3 TO = T.P(toe), HE = T.P(heel);
            T.blob("talus" + S, an, AN, 0.012f * H, {1.f, 0.8f, 1.1f}, BodyPart::Foot, Dp, an);
            T.blob("calcaneus" + S, an, HE + Vec3{0.f, 0.004f * H, 0.f}, 0.013f * H, {0.8f, 0.9f, 1.3f}, BodyPart::Foot, Dp, an);
            for (int m = 0; m < 5; ++m) {
                const float sp = sx * (static_cast<float>(m) - 2.f) * 0.011f * H; // m = 0: big toe, medial
                const Vec3 base = AN + Vec3{sp * 0.4f, -0.4f * (AN.y - 0.01f * H), 0.035f * H};
                const Vec3 tip = Vec3{TO.x + sp, 0.012f * H, TO.z + 0.005f * H};
                T.seg("metatarsal" + std::to_string(m) + S, an, base, toe, tip, (m == 0 ? 0.0055f : 0.004f) * H, 1.f,
                      BodyPart::Foot, Dp, an);
            }
            // foot flesh (replaces the toe/heel joint blobs): heel pad, three sole rays from the
            // heel to the ball (flat sole, wide ball), instep over the arch, five toes
            const float L = bp.footLength;
            const float zB = TO.z - 0.02f * L;           // ball line
            T.blob("heelPad" + S, an, Vec3{AN.x, 0.1f * L, HE.z - 0.02f * L}, 0.1f * L, {0.9f, 1.f, 1.15f}, BodyPart::Foot, Mu, an, 0.3f);
            T.seg("ankleFlesh" + S, kn, sh2.at(0.82f, 0.f, 0.f), an, AN + Vec3{0.f, -0.008f * H, 0.004f * H}, 0.7f * bp.ankleR, 1.f,
                  BodyPart::Foot, Mu, an, 0.5f, 0.85f * bp.ankleR);
            for (int k = 0; k < 3; ++k) {
                const float o = static_cast<float>(k - 1);
                const float rb = (k == 0 ? 0.075f : 0.068f) * L;
                T.seg("soleRay" + std::to_string(k) + S, an, Vec3{AN.x + sx * o * 0.035f * L, 0.085f * L, HE.z + 0.04f * L}, an,
                      Vec3{TO.x + sx * o * 0.1f * L, rb + 0.004f * L, zB - 0.015f * L * (o + 1.f)}, 0.085f * L, 1.f,
                      BodyPart::Foot, Mu, an, 0.3f, rb);
            }
            T.seg("instep" + S, an, AN + Vec3{0.f, -0.03f * L, 0.08f * L}, an, Vec3{TO.x - sx * 0.02f * L, 0.12f * L, zB - 0.2f * L},
                  0.085f * L, 1.f, BodyPart::Foot, Mu, an, 0.3f, 0.07f * L);
            for (int m = 0; m < 5; ++m) {
                const float big = m == 0 ? 1.f : 0.f;
                const float x = TO.x + sx * (m == 0 ? -0.105f : -0.035f + 0.045f * static_cast<float>(m - 1)) * L;
                const float z0 = zB - 0.03f * L * static_cast<float>(m);
                const float len = (big > 0.f ? 0.2f : 0.17f - 0.02f * static_cast<float>(m - 1)) * L;
                const float r = (big > 0.f ? 0.043f : 0.034f - 0.0025f * static_cast<float>(m - 1)) * L;
                T.seg("toeFlesh" + std::to_string(m) + S, toe, Vec3{x, r + 0.006f * L, z0}, toe,
                      Vec3{x + sx * 0.01f * L * static_cast<float>(m), 0.85f * r + 0.002f * L, z0 + len}, r, 1.f,
                      BodyPart::Foot, Mu, toe, 0.14f, 0.85f * r);
            }
        }
        // humerus, radius + ulna, hand
        const Frame ua(SH, EL, sx), fa(EL, WR, sx);
        T.blob("humerusHead" + S, sh, SH + ua.l * (0.004f * H), 0.0135f * H, {1.f, 1.f, 1.f}, BodyPart::ArmUpper, Dp, sh);
        T.seg("humerus" + S, sh, ua.at(0.08f, 0.f, 0.f), sh, ua.at(0.93f, 0.f, 0.f), 0.0088f * H, 1.f, BodyPart::ArmUpper, Dp, sh);
        T.blob("epicondyles" + S, sh, EL + ua.d * (-0.006f * H), 0.012f * H, {1.5f, 0.7f, 0.8f}, BodyPart::ArmUpper, Sk, sh);
        T.blob("olecranon" + S, el, EL - ua.f * (0.012f * H), 0.009f * H, {1.f, 1.1f, 1.f}, BodyPart::ArmLower, Sk, el);
        T.seg("radius" + S, el, fa.at(0.04f, 0.004f * H, 0.006f * H), el, fa.at(0.97f, 0.006f * H, 0.f), 0.0058f * H, 1.f,
              BodyPart::ArmLower, Dp, el);
        T.seg("ulna" + S, el, fa.at(0.f, -0.008f * H, -0.004f * H), el, fa.at(0.96f, -0.005f * H, -0.004f * H), 0.0055f * H, 1.f,
              BodyPart::ArmLower, Dp, el);
        if (hd >= 0) {
            const Vec3 HD = T.P(hd);
            const Frame hf(WR, HD + (HD - WR) * 0.9f, sx);
            T.blob("carpals" + S, wr, hf.at(0.12f, 0.f, 0.f), 0.011f * H, {1.f, 0.8f, 0.6f}, BodyPart::Hand, Dp, wr);
            for (int m = 0; m < 4; ++m) { // metacarpals + 3 phalanges, fingers spread front -> back
                const float zf = (1.f - static_cast<float>(m)) * 0.0105f * H;
                const float lenF = (m == 1 ? 1.f : m == 0 || m == 2 ? 0.94f : 0.78f);
                const Vec3 k0 = hf.at(0.18f, zf * 0.6f, 0.f), k1 = hf.at(0.5f, zf, 0.f);
                T.chain("finger" + std::to_string(m) + S + "_", hd,
                        {k0, k1, hf.at(0.5f + 0.2f * lenF, zf * 1.05f, 0.f), hf.at(0.5f + 0.34f * lenF, zf * 1.1f, 0.f),
                         hf.at(0.5f + 0.45f * lenF, zf * 1.12f, 0.f)},
                        0.0042f * H, BodyPart::Hand, Dp, wr);
            }
            T.chain("thumb" + S + "_", hd, {hf.at(0.15f, 0.012f * H, 0.f), hf.at(0.32f, 0.026f * H, 0.f),
                                            hf.at(0.45f, 0.034f * H, 0.f), hf.at(0.56f, 0.038f * H, 0.f)},
                    0.0046f * H, BodyPart::Hand, Dp, wr);
            // hand flesh (skin layer over the hand bones): palm from metacarpal pads, fingers
            // tapering to the tips, thenar ball under the thumb
            for (int m = 0; m < 4; ++m) {
                const float zf = (1.f - static_cast<float>(m)) * 0.0105f * H;
                const float lenF = (m == 1 ? 1.f : m == 0 || m == 2 ? 0.94f : 0.78f);
                const std::string F = "fleshF" + std::to_string(m) + S;
                T.seg(F + "palm", wr, hf.at(0.1f, zf * 0.4f, 0.f), hd, hf.at(0.5f, zf, 0.f), 0.0085f * H, 1.f, BodyPart::Hand, Mu, wr, 0.3f);
                T.seg(F + "a", hd, hf.at(0.5f, zf, 0.f), hd, hf.at(0.5f + 0.2f * lenF, zf * 1.05f, 0.f), 0.0056f * H, 1.f,
                      BodyPart::Hand, Mu, wr, 0.14f);
                T.seg(F + "b", hd, hf.at(0.5f + 0.2f * lenF, zf * 1.05f, 0.f), hd, hf.at(0.5f + 0.34f * lenF, zf * 1.1f, 0.f),
                      0.0051f * H, 1.f, BodyPart::Hand, Mu, wr, 0.14f);
                T.seg(F + "c", hd, hf.at(0.5f + 0.34f * lenF, zf * 1.1f, 0.f), hd, hf.at(0.5f + 0.43f * lenF, zf * 1.12f, 0.f),
                      0.0046f * H, 1.f, BodyPart::Hand, Mu, wr, 0.14f);
            }
            T.seg("thenar" + S, wr, hf.at(0.12f, 0.008f * H, 0.f), hd, hf.at(0.28f, 0.02f * H, 0.f), 0.0062f * H, 1.f,
                  BodyPart::Hand, Mu, wr, 0.14f);
            T.seg("fleshThumbA" + S, hd, hf.at(0.3f, 0.026f * H, 0.f), hd, hf.at(0.45f, 0.034f * H, 0.f), 0.0047f * H, 1.f,
                  BodyPart::Hand, Mu, wr, 0.14f);
            T.seg("fleshThumbB" + S, hd, hf.at(0.45f, 0.034f * H, 0.f), hd, hf.at(0.55f, 0.038f * H, 0.f), 0.0042f * H, 1.f,
                  BodyPart::Hand, Mu, wr, 0.14f);
        }

        // ===== Stage 2: muscles ===================================================================
        // muscle radii relative to the blueprint limb radii (the skin hull adds the rest; tuned
        // against the reference silhouettes: slim limbs)
        const float rU = 0.72f * bp.upperArmR, rF = 0.68f * bp.forearmR, rT = 0.72f * bp.thighR, rK = bp.kneeR;
        // shoulder girdle + arm
        const Vec3 delIns = ua.at(0.45f, 0.f, 0.55f * rU);
        T.seg("deltoidA" + S, torso, acrom + Vec3{-sx * 0.02f * H, -0.004f * H, 0.022f * H}, sh, delIns, 0.72f * rU * mus, 0.35f,
              BodyPart::ArmUpper, Mu, sh);
        T.seg("deltoidM" + S, torso, acrom + ua.l * (0.006f * H), sh, delIns, 0.78f * rU * mus, 0.35f, BodyPart::ArmUpper, Mu, sh);
        T.seg("deltoidP" + S, torso, acrom + Vec3{-sx * 0.02f * H, -0.004f * H, -0.022f * H}, sh, delIns, 0.72f * rU * mus, 0.35f,
              BodyPart::ArmUpper, Mu, sh);
        T.seg("biceps" + S, torso, ua.at(0.05f, 0.45f * rU, -0.2f * rU), el, fa.at(0.08f, 0.35f * rU, 0.f), 0.62f * rU * mus, 0.28f,
              BodyPart::ArmUpper, Mu, sh);
        T.seg("brachialis" + S, sh, ua.at(0.45f, 0.15f * rU, 0.1f * rU), el, fa.at(0.06f, 0.2f * rU, 0.f), 0.5f * rU * mus, 0.4f,
              BodyPart::ArmUpper, Mu, sh);
        T.seg("triceps" + S, torso, ua.at(0.02f, -0.45f * rU, -0.15f * rU), el, EL - ua.f * (0.012f * H), 0.68f * rU * mus, 0.32f,
              BodyPart::ArmUpper, Mu, sh);
        T.seg("tricepsLat" + S, sh, ua.at(0.2f, -0.35f * rU, 0.4f * rU), el, EL - ua.f * (0.01f * H), 0.46f * rU * mus, 0.35f,
              BodyPart::ArmUpper, Mu, sh);
        T.seg("brachioradialis" + S, sh, ua.at(0.7f, 0.15f * rU, 0.55f * rU), el, fa.at(0.92f, 0.45f * rF, 0.2f * rF),
              0.6f * rF * mus, 0.3f, BodyPart::ArmLower, Mu, el);
        T.seg("flexors" + S, el, EL + ua.l * (-0.011f * H), el, fa.at(0.9f, 0.1f * rF, -0.35f * rF), 0.7f * rF * mus, 0.32f,
              BodyPart::ArmLower, Mu, el);
        T.seg("extensors" + S, el, EL + ua.l * (0.011f * H), el, fa.at(0.9f, -0.2f * rF, 0.35f * rF), 0.62f * rF * mus, 0.32f,
              BodyPart::ArmLower, Mu, el);
        // chest + back
        const Vec3 pecIns = ua.at(0.17f, 0.35f * rU, -0.1f * rU);
        for (int k = 0; k < 3; ++k) {
            const Vec3 o = k == 0 ? Vec3{sx * 0.45f * std::fabs(acrom.x), yS - 0.016f * H, zCore - 0.022f * H}
                         : Vec3{sx * 0.018f * H, sternTop.y - (k == 1 ? 0.045f : 0.1f) * H, zCore - 0.012f * H};
            T.seg("pectoral" + std::to_string(k) + S, torso, o, sh, pecIns, (k == 1 ? 0.03f : 0.025f) * H * mus, 0.45f,
                  BodyPart::Torso, Mu, torso);
        }
        T.seg("latissimus" + S, waist, Vec3{sx * 0.035f * H, W.y - 0.01f * H, W.z - 0.4f * waD}, sh, ua.at(0.02f, -0.45f * rU, -0.3f * rU),
              (male ? 0.018f : 0.018f - 0.003f * P) * H * mus, 0.25f, BodyPart::Torso, Mu, torso);
        T.blob("latWing" + S, torso, Vec3{sx * (male ? 0.34f : 0.34f - 0.04f * P) * chW, C.y - 0.07f * H, C.z - 0.2f * chD}, 0.026f * H * mus, {0.45f, 1.35f, 0.9f},
               BodyPart::Torso, Mu, torso);
        for (int k = 0; k < 4; ++k)
            T.blob("serratus" + std::to_string(k) + S, torso,
                   Vec3{sx * (0.34f - (male ? 0.f : 0.012f * P) * static_cast<float>(k)) * chW, C.y - (0.01f + 0.028f * static_cast<float>(k)) * H, C.z + 0.18f * chD}, 0.008f * H * mus,
                   {0.6f, 0.75f, 1.2f}, BodyPart::Torso, Mu, torso);
        T.seg("trapUpper" + S, neck, c7 + Vec3{sx * 0.012f * H, 0.025f * H, -0.004f * H}, torso, acrom - Vec3{sx * 0.02f * H, 0.006f * H, 0.014f * H},
              0.012f * H * mus, 0.5f, BodyPart::Neck, Mu, neck);
        // trapezius slope neck -> shoulder (the shoulders were a flat shelf without it)
        T.blob("trapSlope" + S, torso, Vec3{sx * 0.065f * H, yS - 0.012f * H, C.z - 0.18f * chD}, 0.036f * H * mus,
               {1.55f, 0.5f, 1.05f}, BodyPart::Torso, Mu, torso);
        T.seg("trapMid" + S, torso, c7 + Vec3{0.f, -0.03f * H, -0.004f * H}, torso, acrom + Vec3{-sx * 0.035f * H, -0.02f * H, -0.03f * H},
              0.018f * H * mus, 0.55f, BodyPart::Torso, Mu, torso);
        T.seg("trapLow" + S, torso, thor + Vec3{0.f, -0.08f * H, -0.012f * H}, torso, Vec3{sx * 0.06f * H, yS - 0.06f * H, zB + 0.03f * H},
              0.01f * H * mus, 0.5f, BodyPart::Torso, Mu, torso); // a thin sheet over the erectors
        T.seg("erector" + S, pelvis, sacrum + Vec3{sx * 0.024f * H, 0.02f * H, 0.006f * H}, torso,
              thor + Vec3{sx * 0.022f * H, 0.04f * H, 0.006f * H}, 0.016f * H * mus, 0.55f, BodyPart::Torso, Mu, waist);
        // abdomen: rectus (4 segments = "six pack"), external oblique
        for (int k = 0; k < 4; ++k) {
            const float u = static_cast<float>(k) / 3.f;
            const float y = (C.y - 0.105f * H) + u * (Pv.y - 0.01f * H - (C.y - 0.105f * H));
            const float zA = fuhgl::math::lerp(Vec3{0.f, 0.f, zF - 0.035f * H}, Vec3{0.f, 0.f, Pv.z + 0.26f * hiD}, u).z +
                             (0.5f * waD + W.z - (zF - 0.03f * H)) * std::sin(fuhgl::math::kPi * u) * 0.15f;
            T.blob("rectusAbd" + std::to_string(k) + S, k < 2 ? torso : waist, Vec3{sx * 0.026f * H, y, zA},
                   (k == 3 ? 0.02f : 0.022f) * H, {k == 3 ? 0.8f : 0.92f, k == 3 ? 1.1f : 0.82f, 0.28f}, BodyPart::Torso, Mu, waist);
        }
        T.blob("oblique" + S, waist, Vec3{sx * 0.36f * waW, W.y - 0.01f * H, W.z + 0.03f * waD}, 0.026f * H, {0.5f, 1.25f, 0.9f},
               BodyPart::Torso, Mu, waist);
        // hip + thigh
        const Vec3 asis = HP + th.l * (0.022f * H) + Vec3{0.f, 0.075f * H, 0.035f * H};
        const Vec3 patTop = KN + Vec3{0.f, 0.025f * H, 0.022f * H};
        T.blob("gluteusMax" + S, pelvis, Vec3{sx * 0.055f * H, HP.y - 0.005f * H, Pv.z - 0.04f * H},
               0.046f * H * (0.8f + 0.2f * mus), {0.82f, 1.05f, 0.55f}, BodyPart::Torso, Mu, pelvis);
        // women: lower and flatter (the hip curve peaks at the trochanters, the waist stays narrow)
        T.blob("gluteusMed" + S, pelvis, Vec3{sx * 0.33f * hiW, Pv.y + (0.03f - (male ? 0.f : 0.025f * P)) * H, Pv.z - 0.02f * H}, 0.028f * H * mus,
               {0.55f, 0.9f, 1.1f}, BodyPart::Torso, Mu, pelvis);
        T.seg("rectusFem" + S, pelvis, asis + Vec3{-sx * 0.01f * H, -0.012f * H, 0.f}, kn, patTop, 0.42f * rT * mus, 0.32f,
              BodyPart::LegUpper, Mu, hp);
        T.seg("vastusLat" + S, hp, troch - Vec3{0.f, 0.03f * H, 0.f} - th.l * (0.35f * rT) + th.f * (0.15f * rT), kn,
              KN + th.l * (0.4f * rT) + Vec3{0.f, 0.045f * H, 0.012f * H}, 0.46f * rT * mus, 0.42f, BodyPart::LegUpper, Mu, hp);
        T.blob("vastusMed" + S, hp, KN + Vec3{0.f, 0.07f * H, 0.f} - th.l * (0.42f * rT) + th.f * (0.22f * rT), 0.4f * rT * mus,
               {0.9f, 1.45f, 0.9f}, BodyPart::LegUpper, Mu, hp);
        T.seg("adductors" + S, pelvis, Vec3{sx * 0.03f * H, Pv.y - 0.07f * H, Pv.z + 0.2f * hiD}, hp, th.at(0.62f, -0.1f * rT, -0.45f * rT),
              0.4f * rT * mus, 0.5f, BodyPart::LegUpper, Mu, hp);
        T.seg("sartorius" + S, pelvis, asis, kn, KN - th.l * (0.5f * rT) + Vec3{0.f, -0.03f * H, -0.004f * H}, 0.16f * rT * mus, 0.75f,
              BodyPart::LegUpper, Mu, hp);
        T.seg("bicepsFem" + S, pelvis, Vec3{sx * 0.05f * H, Pv.y - 0.08f * H, Pv.z - 0.05f * H}, kn,
              KN + th.l * (0.4f * rT) - th.f * (0.25f * rT) - Vec3{0.f, 0.025f * H, 0.f}, 0.38f * rT * mus, 0.36f, BodyPart::LegUpper, Mu, hp);
        T.seg("semitend" + S, pelvis, Vec3{sx * 0.045f * H, Pv.y - 0.085f * H, Pv.z - 0.045f * H}, kn,
              KN - th.l * (0.4f * rT) - th.f * (0.25f * rT) - Vec3{0.f, 0.03f * H, 0.f}, 0.38f * rT * mus, 0.36f, BodyPart::LegUpper, Mu, hp);
        // lower leg
        const Frame lg(KN, AN, sx);
        T.seg("gastroM" + S, hp, KN + Vec3{0.f, 0.02f * H, -0.02f * H} - lg.l * (0.012f * H), kn, lg.at(0.5f, -0.028f * H, -0.01f * H),
              0.024f * H * mus, 0.35f, BodyPart::LegLower, Mu, kn);
        T.seg("gastroL" + S, hp, KN + Vec3{0.f, 0.02f * H, -0.02f * H} + lg.l * (0.012f * H), kn, lg.at(0.45f, -0.026f * H, 0.01f * H),
              0.021f * H * mus, 0.35f, BodyPart::LegLower, Mu, kn);
        // (ends higher and closer to the bone: the lower leg was 1-2 cm too deep vs. the sheet)
        T.seg("soleus" + S, kn, lg.at(0.2f, -0.012f * H, 0.f), kn, lg.at(0.74f, -0.01f * H, 0.f), 0.02f * H * mus, 0.3f,
              BodyPart::LegLower, Mu, kn);
        if (heel >= 0)
            T.seg("achilles" + S, kn, lg.at(0.62f, -0.018f * H, 0.f), an, T.P(heel) + Vec3{0.f, 0.012f * H, -0.004f * H}, 0.005f * H,
                  1.f, BodyPart::LegLower, Mu, an);
        T.seg("tibialisAnt" + S, kn, lg.at(0.08f, 0.009f * H, 0.012f * H), kn, lg.at(0.84f, 0.012f * H, 0.f), 0.013f * H * mus, 0.32f,
              BodyPart::LegLower, Mu, kn);
        T.seg("peroneus" + S, kn, lg.at(0.08f, -0.002f * H, 0.02f * H), kn, lg.at(0.85f, -0.006f * H, 0.015f * H), 0.012f * H * mus, 0.38f,
              BodyPart::LegLower, Mu, kn);
        (void)rK;
        // neck: sternocleidomastoid from behind the ear to the sternum
        T.seg("sternoMast" + S, head, hc + Vec3{sx * 0.15f, -0.12f, -0.13f} * hh, torso, sternTop + Vec3{sx * 0.012f * H, 0.f, 0.f},
              (male ? 0.0065f : 0.0052f) * H, 0.5f, BodyPart::Neck, Mu, neck);
        // jaw muscles (part Head: not part of the skin hull, the face keeps its sculpted shape)
        T.seg("masseter" + S, head, hc + Vec3{sx * 0.26f, -0.05f, 0.12f} * hh, jaw, hc + Vec3{sx * 0.22f, -0.3f, 0.02f} * hh,
              0.045f * hh, 0.6f, BodyPart::Head, Mu, head);
        T.blob("temporalis" + S, head, hc + Vec3{sx * 0.3f, 0.1f, 0.02f} * hh, 0.14f * hh, {0.35f, 1.f, 1.1f}, BodyPart::Head, Mu, head);

        // ===== fat pads ============================================================================
        const float femF = male ? 0.f : P;
        if (femF > 0.05f) {
            T.blob("hipFat" + S, pelvis, Vec3{sx * 0.32f * hiW, HP.y - 0.05f * H, Pv.z - 0.01f * H},
                   0.034f * H * (0.75f + 0.5f * fat) * femF, {0.7f, 1.5f, 1.f}, BodyPart::Torso, Ft, hp);
            T.blob("buttockFat" + S, pelvis, Vec3{sx * 0.06f * H, HP.y - 0.02f * H, Pv.z - 0.052f * H},
                   0.034f * H * (0.7f + 0.6f * fat) * femF, {1.f, 1.f, 0.8f}, BodyPart::Torso, Ft, pelvis);
            T.blob("thighFat" + S, hp, th.at(0.3f, 0.f, 0.2f * rT), 0.75f * rT * (0.7f + 0.5f * fat) * femF, {1.f, 1.5f, 1.f},
                   BodyPart::LegUpper, Ft, hp);
        }
    }
    // neck core (deep neck muscles), larynx; torso cores: the volumes inside the rib cage,
    // abdomen and pelvis that hold the blueprint silhouette (intercostals, viscera, iliacus)
    T.seg("neckCore", head, atlas + Vec3{0.f, 0.f, 0.01f * H}, torso, Vec3{0.f, yS - 0.005f * H, C.z - 0.06f * chD},
          0.7f * bp.neckR, 0.92f, BodyPart::Neck, Mu, neck);
    if (male) T.blob("larynx", neck, Vec3{0.f, yS + 0.035f * H, C.z + 0.2f * chD}, 0.003f * H * P + 1e-4f, {1.f, 1.3f, 1.f},
                     BodyPart::Neck, Mu, neck);
    // upper chest under the clavicles (clavicular pectoral heads, platysma): no pit between
    // the neck and the chest
    T.blob("upperChest", torso, Vec3{0.f, yS - 0.035f * H, zF - 0.05f * H}, 0.03f * H, {2.4f, 0.75f, 0.7f},
           BodyPart::Torso, Mu, torso);
    T.blob("chestCore", torso, C, 0.44f * chD, {0.5f * chW / (0.5f * chD) * 0.9f, 0.36f * bp.trunkLength / (0.5f * chD), 0.8f},
           BodyPart::Torso, Mu, torso, 1.2f);
    T.blob("abdomenCore", waist, W + Vec3{0.f, 0.f, -0.02f * waD}, 0.42f * waD,
           {0.5f * waW / (0.5f * waD) * 0.7f, 0.28f * bp.trunkLength / (0.5f * waD), 0.74f}, BodyPart::Torso, Mu, waist, 1.2f);
    // lumbar mass (thoracolumbar fascia over the erectors, quadratus lumborum): fills the lower
    // back between ribs and sacrum - without it the midline sank ~6 cm above the sacrum and the
    // buttocks started with a step
    T.blob("lumbarMass", waist, Vec3{0.f, 0.5f * (W.y + Pv.y), 0.5f * (W.z + Pv.z) - 0.22f * hiD}, 0.42f * waW,
           {1.f, 1.1f, 0.45f}, BodyPart::Torso, Mu, waist, 1.2f);
    T.blob("pelvisCore", pelvis, Pv - Vec3{0.f, 0.025f * H, 0.06f * hiD}, // reaches down to the crotch (sheet: ~0.46 H)
           0.45f * hiD, {0.5f * hiW / (0.5f * hiD) * 0.8f, 0.22f * bp.trunkLength / (0.5f * hiD), 0.7f},
           BodyPart::Torso, Mu, pelvis, 1.2f);
    // (belly fat: the blueprint's "belly" node, converted to the fat layer above)
    // skull: cranium, face skeleton, mandible (part Head: inside the sculpted head)
    T.blob("cranium", head, hc + Vec3{0.f, 0.08f, -0.03f} * hh, 0.4f * hh, {0.72f, 0.84f, 0.98f}, BodyPart::Head, Sk, head);
    T.blob("maxillaBone", head, hc + Vec3{0.f, -0.17f, 0.26f} * hh, 0.12f * hh, {0.95f, 0.9f, 0.75f}, BodyPart::Head, Sk, head);
    const float fw = 1.f + 0.12f * bp.face.width + 0.05f * bp.face.cheekbones;   // bones follow the face shape
    const float fj = 1.f + 0.12f * bp.face.width + 0.08f * bp.face.jaw;
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const std::string S = sd == 0 ? "L" : "R";
        T.seg("zygomatic" + S, head, hc + Vec3{sx * 0.2f * fw, -0.03f, 0.22f} * hh, head, hc + Vec3{sx * 0.28f * fw, -0.03f, -0.02f} * hh,
              0.026f * hh, 1.f, BodyPart::Head, Sk, head);
        T.chain("mandible" + S + "_", jaw,
                // gonion: ~90 deg jaw angle (male), more obtuse, higher angle (female)
                {hc + Vec3{sx * 0.25f * fw, -0.08f, -0.04f} * hh,
                 hc + Vec3{sx * (male ? 0.225f : 0.205f) * fj, (male ? -0.31f : -0.28f) - 0.025f * bp.face.length, male ? -0.03f : 0.f} * hh,
                 hc + Vec3{sx * 0.13f * fj, -0.43f - 0.035f * bp.face.length, 0.2f} * hh, hc + Vec3{0.f, -0.45f - 0.035f * bp.face.length, 0.3f} * hh},
                0.034f * hh, BodyPart::Head, Sk, jaw);
    }
    for (int sd = 0; sd < 2; ++sd) {
        const float sx = sd == 0 ? -1.f : 1.f;
        const int ey = T.find(sd == 0 ? "eyeL" : "eyeR");
        if (ey < 0) continue;
        // orbits: lower, more rectangular (male) vs rounder (female)
        const int o = T.blob(sd == 0 ? "orbitL" : "orbitR", head, T.P(ey) + Vec3{0.f, (male ? -0.006f : 0.004f) * P * hh, 0.01f * hh},
                             0.1f * hh, male ? Vec3{1.05f + 0.1f * P, 0.95f - 0.08f * P, 1.1f} : Vec3{1.05f - 0.04f * P, 0.95f + 0.04f * P, 1.1f},
                             BodyPart::Head, Sk, head);
        skel.nodes[static_cast<std::size_t>(o)].carve = true;
        // mastoid process behind the ear (large in males)
        T.blob("mastoid" + std::string(sd == 0 ? "L" : "R"), head, hc + Vec3{sx * 0.24f, -0.19f, -0.1f} * hh,
               (0.03f + (male ? 0.018f : 0.004f) * P) * hh, {0.8f, 1.3f, 0.9f}, BodyPart::Head, Sk, head);
        // supraorbital ridge over the orbit (strong in males)
        if (male && P > 0.05f)
            T.blob("supraorbital" + std::string(sd == 0 ? "L" : "R"), head, T.P(ey) + Vec3{sx * 0.01f, 0.075f, 0.06f} * hh,
                   0.035f * P * hh, {2.f, 0.6f, 0.8f}, BodyPart::Head, Sk, head);
    }
    {
        const int na = T.blob("nasalAperture", head, hc + Vec3{0.f, -0.12f, 0.36f} * hh, 0.05f * hh, {0.7f, 1.2f, 1.f},
                              BodyPart::Head, Sk, head);
        skel.nodes[static_cast<std::size_t>(na)].carve = true;
    }
    // chin (mental protuberance): broad and square (male) vs small and pointed (female)
    T.blob("mentalProtuberance", jaw, hc + Vec3{0.f, -0.44f, 0.3f} * hh, 0.04f * hh,
           male ? Vec3{1.f + 0.8f * P, 0.9f, 0.8f} : Vec3{1.f, 1.f, 0.9f}, BodyPart::Head, Sk, jaw);
    // Two dental arches, sixteen independent crowns per arch. The front
    // teeth follow the actual mouth landmark, while posterior teeth bend
    // back along the jaw. Keep indices stable for age/decay morphs.
    const int mouthSlit = T.find("mouthSlit");
    const Vec3 mouthCenter = mouthSlit >= 0 ? T.P(mouthSlit) : hc + Vec3{0.f, -0.27f, 0.32f} * hh;
    const float archWidth = mouthSlit >= 0 ? skel.nodes[mouthSlit].radius / (0.09f * hh) : 1.f;
    for (int row = 0; row < 2; ++row) {
        const int parent = row == 0 ? head : jaw;
        const float rowSign = row == 0 ? 1.f : -1.f;
        for (int side = 0; side < 2; ++side) {
            const float sx = side == 0 ? -1.f : 1.f;
            for (int tooth = 0; tooth < 8; ++tooth) {
                const float t = (static_cast<float>(tooth) + 0.5f) / 8.f;
                const float angle = t * 1.5f;
                const float x = sx * std::sin(angle) * 0.15f * archWidth;
                const float z = -0.045f - (1.f - std::cos(angle)) * 0.18f;
                const float size = tooth < 2 ? 0.016f : tooth == 2 ? 0.018f : tooth < 5 ? 0.020f : 0.023f;
                const Vec3 shape = tooth < 2 ? Vec3{0.83f, 1.45f, 0.62f} :
                                   tooth == 2 ? Vec3{0.75f, 1.55f, 0.80f} :
                                                Vec3{0.86f, 0.96f, 1.12f};
                const std::string name = std::string(row == 0 ? "teethUpper" : "teethLower") +
                                         (side == 0 ? "L" : "R") + std::to_string(tooth);
                T.blob(name, parent, mouthCenter + Vec3{x, rowSign * 0.026f, z} * hh,
                       size * hh, shape, BodyPart::Head, Sk, parent, 0.035f);
            }
        }
    }
    skel.finalize();
}

// --- anatomy view paint -----------------------------------------------------------------

void paintAnatomyView(SurfaceMasks& surf, const Skeleton& skel, AnatomyView view) {
    const auto& prims = skel.prims();
    const Noise nz(0x5EEDu);
    for (std::uint32_t vi = 0; vi < surf.mesh.vertexCount(); ++vi) {
        float* v = &surf.mesh.vertices[static_cast<std::size_t>(vi) * 11u];
        const Vec3 p{v[0], v[1], v[2]};
        float best = 1e9f;
        int bi = -1;
        for (int i = 0; i < static_cast<int>(prims.size()); ++i) {
            const Skeleton::Prim& pr = prims[static_cast<std::size_t>(i)];
            if (pr.carve || pr.layer == TissueLayer::Body || pr.layer == TissueLayer::Fat || pr.layer == TissueLayer::Skin) continue;
            if (view == AnatomyView::Skeleton && pr.layer != TissueLayer::Skeletal && pr.layer != TissueLayer::DeepBone) continue;
            const float d = primDistance(pr, p);
            if (d < best) { best = d; bi = i; }
        }
        Vec3 col{0.86f, 0.82f, 0.7f}; // bone ivory
        if (bi >= 0) {
            const Skeleton::Prim& pr = prims[static_cast<std::size_t>(bi)];
            if (pr.layer == TissueLayer::Muscle) {
                // muscle red with fiber streaks along the belly; tendons whiten toward the ends
                float t = 0.5f;
                Vec3 axis{0.f, 1.f, 0.f};
                if (pr.capsule) {
                    const Vec3 ab = pr.b - pr.a;
                    const float l2 = fuhgl::math::dot(ab, ab);
                    t = l2 > 1e-12f ? fuhgl::math::clamp(fuhgl::math::dot(p - pr.a, ab) / l2, 0.f, 1.f) : 0.5f;
                    axis = fuhgl::math::normalize(ab);
                }
                const Vec3 perp = p - axis * fuhgl::math::dot(p, axis);
                const float fiber = 0.5f + 0.5f * nz.simplex3(perp.x * 900.f, perp.y * 900.f, perp.z * 900.f);
                col = Vec3{0.56f, 0.15f, 0.12f} * (0.82f + 0.3f * fiber);
                const float tend = pr.capsule ? fuhgl::math::smoothstep(0.12f, 0.02f, std::fmin(t, 1.f - t)) * (1.f - pr.tendon) * 1.2f : 0.f;
                col = fuhgl::math::lerp(col, Vec3{0.86f, 0.8f, 0.74f}, fuhgl::math::clamp(tend, 0.f, 1.f));
            } else {
                const float g = 0.5f + 0.5f * nz.simplex3(p.x * 300.f, p.y * 300.f, p.z * 300.f);
                col = Vec3{0.86f, 0.82f, 0.7f} * (0.9f + 0.12f * g);
            }
        }
        const float shade = std::fmin(1.f, std::fmax(0.35f, v[6])); // curvature shade from extraction
        v[6] = col.x * shade;
        v[7] = col.y * shade;
        v[8] = col.z * shade;
    }
}

} // namespace fuhglgraphics::procedural
