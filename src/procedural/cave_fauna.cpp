// PA-3e: cave fauna (see cave_fauna.hpp).
//
// Every creature is built in the order of the character pipeline:
//   1. joints  - the rig skeleton with all proportions (model units = decimeters),
//   2. bones / muscles / skin - the layered anatomy SDF over those joints
//      (bat wings: membranes spanned over the finger joints), meshed by
//      extractSurface(),
//   3. color   - fur / cuticle / skin, keratin, eyes, gills and fins from the
//      nearest joint, times the curvature shade of extractSurface().
// The mesh is then scaled to meters and moved so that its origin is the point
// that touches the world.
#include "fuhglgraphics/procedural/cave_fauna.hpp"
#include "grown_detail.hpp"
#include <fuhglgraphics/procedural/creaturegen.hpp>
#include <fuhglgraphics/math/noise.hpp>

namespace fuhglgraphics::procedural {
namespace {
using namespace grown;
using fuhgl::math::cross;
using fuhgl::math::dot;
using fuhgl::math::length;

// ---------------------------------------------------------------------------
// coloring roles per joint
enum class Role : std::uint8_t { Body, Belly, Head, Ear, Eye, Claw, Membrane, Leg, Abdomen, Gill, Fin, Fang };

struct Built {
    Skeleton skel;
    std::vector<Role> roles;  // per node
    Anatomy an;
    Vec3 origin{0, 0, 0};     // model-space point that becomes the creature origin
    bool flipHanging = false; // roosting bat: rotate head-down
    float roughness = .6f;
};

struct Builder {
    Built& b;
    int add(const char* name, int parent, Vec3 off, float r, Vec3 ell, BodyPart part, Role role,
            bool link = true, float blend = 1.f) {
        const int i = b.skel.addNode(name, parent, off, r, ell, part, blend);
        if (!link) {
            b.skel.nodes[static_cast<std::size_t>(i)].linkToParent = false;
            b.skel.nodes[static_cast<std::size_t>(i)].structural = true;
        }
        b.roles.push_back(role);
        return i;
    }
};

std::string sideName(const char* base, int side) { return std::string(base) + (side < 0 ? "L" : "R"); }

Vec3 rotZ(Vec3 v, float a) {
    const float c = dm::cos(a), s = dm::sin(a);
    return {c * v.x - s * v.y, s * v.x + c * v.y, v.z};
}

// ---------------------------------------------------------------------------
// 1. joints per kind (model units: decimeters, +Z forward, +Y up)

void buildBat(Built& out, Rng& rng, float phase, bool roosting) {
    Builder B{out};
    const float w = roosting ? 0.f : 1.f;                 // wing spread
    const float flap = roosting ? 0.f : .45f * dm::sin(kTwoPi * phase);
    const float earH = rng.range(1.35f, 1.8f), snout = rng.range(.9f, 1.15f);
    const int torso = B.add("torso", -1, {0, 0, 0}, .2f, {1, .85f, 1.9f}, BodyPart::Torso, Role::Body);
    B.add("belly", torso, {0, -.07f, .02f}, .15f, {1, .7f, 1.6f}, BodyPart::Torso, Role::Belly, false);
    const int neck = B.add("neck", torso, {0, .05f, .3f}, .14f, {1, 1, 1}, BodyPart::Neck, Role::Body);
    const int head = B.add("head", neck, {0, .04f, .16f}, .15f, {1, .9f, 1.15f}, BodyPart::Head, Role::Head);
    B.add("snout", head, {0, -.03f, .15f * snout}, .075f, {1, .8f, 1.1f}, BodyPart::Head, Role::Head);
    B.add("jaw", head, {0, -.07f, .08f}, .06f, {1, .5f, 1.2f}, BodyPart::Jaw, Role::Head);
    for (int side : {-1, 1}) {
        const float sx = static_cast<float>(side);
        B.add(sideName("ear", side).c_str(), head, {sx * .095f, .13f, -.03f}, .085f, {.32f, earH, .85f},
              BodyPart::Head, Role::Ear, false);
        B.add(sideName("eye", side).c_str(), head, {sx * .075f, .05f, .1f}, .024f, {1, 1, 1}, BodyPart::Eye,
              Role::Eye, false);
    }
    // arms and fingers: offsets of the spread wing, mixed toward the folded wing;
    // the whole wing (all offsets below the shoulder) rolls about +Z for the flap
    const auto wing = [&](Vec3 spread, Vec3 folded, float sx) {
        const Vec3 o = mix3({folded.x * sx, folded.y, folded.z}, {spread.x * sx, spread.y, spread.z}, w);
        return rotZ(o, flap * sx);
    };
    const float span = rng.range(.92f, 1.08f);
    std::vector<int> wrist(2), shoulder(2), hip(2), ankle(2), tips[2], scallops[2];
    for (int s = 0; s < 2; ++s) {
        const int side = s == 0 ? -1 : 1;
        const float sx = static_cast<float>(side);
        shoulder[s] = B.add(sideName("shoulder", side).c_str(), torso, {sx * .12f, .07f, .17f}, .07f, {1, 1, 1},
                            BodyPart::ArmUpper, Role::Body);
        const int elbow = B.add(sideName("elbow", side).c_str(), shoulder[s],
                                wing({.55f * span, .06f, -.15f}, {.06f, -.04f, -.42f}, sx), .045f, {1, 1, 1},
                                BodyPart::ArmLower, Role::Membrane);
        wrist[s] = B.add(sideName("wrist", side).c_str(), elbow,
                         wing({.75f * span, .04f, .22f}, {.02f, .02f, .6f}, sx), .035f, {1, 1, 1}, BodyPart::Hand,
                         Role::Membrane);
        B.add(sideName("thumb", side).c_str(), wrist[s], wing({.03f, .05f, .1f}, {.02f, .04f, .08f}, sx), .02f,
              {1, 1, 1}, BodyPart::Horn, Role::Claw);
        // digits 2..5: (mid, tip) spread offsets; folded they lie back along the forearm
        const Vec3 mids[4] = {{.35f, .03f, .1f}, {.45f, 0, -.04f}, {.34f, 0, -.3f}, {.12f, 0, -.42f}};
        const Vec3 ends[4] = {{.3f, 0, .03f}, {.5f, -.01f, -.2f}, {.22f, 0, -.38f}, {.02f, 0, -.4f}};
        for (int d = 0; d < 4; ++d) {
            const float fd = .012f * static_cast<float>(d);
            const std::string nm = "digit" + std::to_string(d + 2);
            const int mid = B.add(sideName((nm + "a").c_str(), side).c_str(), wrist[s],
                                  wing(mids[d] * span, {fd, -.01f - fd, -.3f}, sx), .026f, {1, 1, 1},
                                  BodyPart::Hand, Role::Membrane);
            tips[s].push_back(B.add(sideName((nm + "b").c_str(), side).c_str(), mid,
                                    wing(ends[d] * span, {fd * .5f, -.01f, -.26f}, sx), .017f, {1, 1, 1},
                                    BodyPart::Hand, Role::Membrane));
        }
        // scalloped trailing edge: rig points between the finger tips, pulled toward
        // the wrist (no geometry; the wing skin is spanned over them)
        for (int d = 0; d < 3; ++d) {
            const auto tipOf = [&](int k, bool spread) {
                const float fk = .012f * static_cast<float>(k);
                return spread ? (mids[k] + ends[k]) * span : Vec3{fk * 1.5f, -.02f - fk, -.56f};
            };
            const int sc = B.add(sideName(("scallop" + std::to_string(d)).c_str(), side).c_str(), wrist[s],
                                 wing((tipOf(d, true) + tipOf(d + 1, true)) * (.5f * (d == 0 ? .9f : .78f)),
                                      (tipOf(d, false) + tipOf(d + 1, false)) * .5f, sx),
                                 .01f, {1, 1, 1}, BodyPart::Hand, Role::Membrane);
            out.skel.nodes[static_cast<std::size_t>(sc)].noGeometry = true;
            scallops[s].push_back(sc);
        }
        hip[s] = B.add(sideName("hip", side).c_str(), torso, {sx * .11f, -.06f, -.25f}, .05f, {1, 1, 1},
                       BodyPart::LegUpper, Role::Body);
        const int knee = B.add(sideName("knee", side).c_str(), hip[s],
                               mix3({sx * .06f, 0, -.16f}, {sx * .14f, -.02f, -.1f}, w), .035f, {1, 1, 1},
                               BodyPart::LegLower, Role::Leg);
        ankle[s] = B.add(sideName("ankle", side).c_str(), knee, mix3({0, 0, -.16f}, {sx * .07f, 0, -.1f}, w), .03f,
                         {1, 1, 1}, BodyPart::LegLower, Role::Leg);
        B.add(sideName("toes", side).c_str(), ankle[s], {0, roosting ? 0.f : -.01f, -.07f}, .016f, {1, .6f, 1.4f},
              BodyPart::Foot, Role::Claw);
    }
    const int tail1 = B.add("tail1", torso, {0, 0, -.38f}, .045f, {1, 1, 1}, BodyPart::Tail, Role::Leg);
    const int tail2 = B.add("tail2", tail1, {0, 0, -.25f}, .028f, {1, 1, 1}, BodyPart::Tail, Role::Leg);
    out.skel.finalize();
    // wing skin: fan from the wrist over the finger tips, ankle, hip and shoulder;
    // tail skin between the ankles and the tail
    for (int s = 0; s < 2; ++s) {
        Skeleton::Membrane m;
        m.halfThickness = .03f;
        m.ring = {wrist[s], tips[s][0], scallops[s][0], tips[s][1], scallops[s][1], tips[s][2], scallops[s][2],
                  tips[s][3], ankle[s], hip[s], shoulder[s]};
        out.skel.membranes.push_back(m);
    }
    Skeleton::Membrane tailSkin;
    tailSkin.halfThickness = .03f;
    tailSkin.ring = {tail2, ankle[0], tail1, ankle[1]};
    out.skel.membranes.push_back(tailSkin);

    out.an.boneBlendK = .01f;
    out.an.muscleBlendK = .04f;
    out.an.skinBlendK = .08f;
    out.an.boneRadiusScale = .6f;
    out.an.sagAmp = 0;
    out.an.detailAmp = .003f;  // fur tufts (thin membranes stay smooth)
    out.an.detailFreq = 30;
    out.an.scaleAmp = 0;
    out.roughness = .85f;
    out.flipHanging = roosting;
    out.origin = roosting ? (out.skel.worldPos(ankle[0]) + out.skel.worldPos(ankle[1])) * .5f + Vec3{0, 0, -.07f}
                          : Vec3{0, 0, 0};
}

void buildSpider(Built& out, Rng& rng, float phase) {
    Builder B{out};
    const float legL = rng.range(.9f, 1.15f), abd = rng.range(.9f, 1.2f);
    const int ceph = B.add("cephalothorax", -1, {0, .17f, .1f}, .12f, {1, .7f, 1.15f}, BodyPart::Torso, Role::Body);
    const int ped = B.add("pedicel", ceph, {0, .02f, -.13f}, .04f, {1, 1, 1}, BodyPart::Neck, Role::Body);
    B.add("abdomen", ped, {0, .06f, -.2f * abd}, .17f * abd, {1, .85f, 1.3f}, BodyPart::Torso, Role::Abdomen);
    const Vec3 eyes[4] = {{.025f, .07f, .12f}, {.06f, .062f, .105f}, {.038f, .088f, .085f}, {.075f, .07f, .07f}};
    for (int side : {-1, 1})
        for (int e = 0; e < 4; ++e) {
            const Vec3 o = eyes[e];
            B.add(sideName(("eye" + std::to_string(e)).c_str(), side).c_str(), ceph,
                  {o.x * static_cast<float>(side), o.y, o.z}, e < 2 ? .02f : .015f, {1, 1, 1}, BodyPart::Eye,
                  Role::Eye, false);
        }
    for (int side : {-1, 1}) {
        const float sx = static_cast<float>(side);
        const int ch = B.add(sideName("chelicera", side).c_str(), ceph, {sx * .032f, -.04f, .13f}, .035f,
                             {1, 1.3f, 1}, BodyPart::Jaw, Role::Body);
        B.add(sideName("fang", side).c_str(), ch, {-sx * .01f, -.06f, .015f}, .014f, {1, 1, 1}, BodyPart::Horn,
              Role::Fang);
        const int p1 = B.add(sideName("palp1", side).c_str(), ceph, {sx * .07f, -.03f, .1f}, .02f, {1, 1, 1},
                             BodyPart::LegUpper, Role::Leg);
        const int p2 = B.add(sideName("palp2", side).c_str(), p1, {sx * .06f, .07f, .1f}, .018f, {1, 1, 1},
                             BodyPart::LegLower, Role::Leg);
        B.add(sideName("palp3", side).c_str(), p2, {sx * .02f, -.12f, .07f}, .016f, {1, 1, 1}, BodyPart::LegLower,
              Role::Leg);
    }
    // eight legs: coxa on the cephalothorax rim, femur up to the high knee, tibia
    // down, metatarsus / tarsus to the ground (y = 0); alternating tetrapod gait
    const float ang[4] = {.6f, 1.3f, 1.92f, 2.55f}, len[4] = {1.15f, 1.f, .95f, 1.1f};
    for (int side : {-1, 1})
        for (int l = 0; l < 4; ++l) {
            const float sx = static_cast<float>(side);
            const float a = ang[l] + rng.range(-.06f, .06f);
            const Vec3 d{sx * dm::sin(a), 0, dm::cos(a)};
            const int group = (l + (side > 0 ? 1 : 0)) % 2;
            const float t = dm::sin(kTwoPi * (phase + .5f * static_cast<float>(group)));
            const float lift = std::max(0.f, t) * .07f, swing = t * .06f;
            const float L = len[l] * legL;
            const std::string n = "leg" + std::to_string(l);
            const int coxa = B.add(sideName((n + "coxa").c_str(), side).c_str(), ceph, d * .1f + Vec3{0, -.03f, 0},
                                   .036f, {1, 1, 1}, BodyPart::LegUpper, Role::Leg);
            const int knee = B.add(sideName((n + "knee").c_str(), side).c_str(), coxa,
                                   d * (.3f * L) + Vec3{0, .22f * L + lift, swing * .5f}, .032f, {1, 1, 1},
                                   BodyPart::LegUpper, Role::Leg);
            const int tib = B.add(sideName((n + "tibia").c_str(), side).c_str(), knee,
                                  d * (.3f * L) + Vec3{0, -.2f * L, swing * .3f}, .024f, {1, 1, 1},
                                  BodyPart::LegLower, Role::Leg);
            // the tarsus tip lands on the ground (lifted during the swing)
            const Vec3 kneeW = Vec3{0, .17f, .1f} + d * .1f + Vec3{0, -.03f, 0} + d * (.3f * L) +
                               Vec3{0, .22f * L + lift, swing * .5f};
            const float tibY = kneeW.y - .2f * L;
            B.add(sideName((n + "tarsus").c_str(), side).c_str(), tib,
                  d * (.2f * L) + Vec3{0, -tibY + .012f + lift * .6f, swing * .2f}, .013f, {1, 1, 1},
                  BodyPart::Foot, Role::Claw);
        }
    out.skel.finalize();
    out.an.boneBlendK = .008f;
    out.an.muscleBlendK = .02f;
    out.an.skinBlendK = .035f;
    out.an.boneRadiusScale = .6f;
    out.an.sagAmp = 0;
    out.an.detailAmp = .003f;
    out.an.detailFreq = 40;
    out.an.scaleAmp = 0;
    out.roughness = .45f;
}

void buildOlm(Built& out, Rng& rng, float phase) {
    Builder B{out};
    const int n = 13;
    const float len = rng.range(2.6f, 3.f);
    // spine: head at +z, tail at -z, lateral S-curve growing toward the tail
    std::vector<Vec3> P(n);
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n - 1); // 0 = snout, 1 = tail tip
        const float z = len * (.5f - t);
        const float amp = .05f + .2f * t * t;
        P[static_cast<std::size_t>(i)] = {amp * dm::sin(kTwoPi * (1.1f * t - phase)), .085f - .02f * t * t, z};
    }
    std::vector<int> spine(n);
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n - 1);
        const Vec3 off = i == 0 ? P[0] : P[static_cast<std::size_t>(i)] - P[static_cast<std::size_t>(i - 1)];
        float r = .1f;
        Vec3 ell{1, .9f, 1};
        BodyPart part = BodyPart::Torso;
        if (i == 0) { r = .07f; ell = {1.15f, .62f, 1.4f}; part = BodyPart::Head; }      // blunt, flat snout
        else if (i == 1) { r = .085f; ell = {1.2f, .7f, 1.2f}; part = BodyPart::Head; } // broad head
        else if (i == 2) { r = .075f; part = BodyPart::Neck; }
        else if (t > .62f) { r = .1f * (1.f - (t - .62f) / .38f * .8f); ell = {.45f, 1.15f + 1.2f * (t - .62f) / .38f, 1}; part = BodyPart::Tail; } // paddle tail
        spine[static_cast<std::size_t>(i)] =
            B.add(("spine" + std::to_string(i)).c_str(), i == 0 ? -1 : spine[static_cast<std::size_t>(i - 1)], off, r,
                  ell, part, i < 2 ? Role::Head : Role::Body);
    }
    // external gills: three feathery tufts per side behind the head
    for (int side : {-1, 1})
        for (int g = 0; g < 3; ++g) {
            const float sx = static_cast<float>(side), fg = static_cast<float>(g);
            const int base = B.add(sideName(("gill" + std::to_string(g)).c_str(), side).c_str(), spine[2],
                                   {sx * .065f, .035f - .025f * fg, .02f - .03f * fg}, .02f, {1, 1, 1}, BodyPart::Fin,
                                   Role::Gill);
            B.add(sideName(("gillTip" + std::to_string(g)).c_str(), side).c_str(), base,
                  {sx * .06f, .045f - .03f * fg, -.06f}, .022f, {1.2f, .7f, 1.4f}, BodyPart::Fin, Role::Gill);
        }
    // tiny limbs: three fingers in front, two toes behind
    const int legAt[2] = {3, 8}, toes[2] = {3, 2};
    for (int k = 0; k < 2; ++k)
        for (int side : {-1, 1}) {
            const float sx = static_cast<float>(side);
            const float step = dm::sin(kTwoPi * (phase + (side > 0 ? .5f : 0.f) + .5f * static_cast<float>(k)));
            const int up = B.add(sideName(("limb" + std::to_string(k)).c_str(), side).c_str(),
                                 spine[static_cast<std::size_t>(legAt[k])], {sx * .08f, -.035f, 0}, .034f, {1, 1, 1},
                                 BodyPart::LegUpper, Role::Body);
            const int lo = B.add(sideName(("limbLow" + std::to_string(k)).c_str(), side).c_str(), up,
                                 {sx * .09f, -.02f, .04f * step}, .026f, {1, 1, 1}, BodyPart::LegLower, Role::Body);
            const int hand = B.add(sideName(("hand" + std::to_string(k)).c_str(), side).c_str(), lo,
                                   {sx * .03f, -.03f, .03f + .02f * step}, .017f, {1, .6f, 1}, BodyPart::Hand,
                                   Role::Belly);
            for (int f = 0; f < toes[k]; ++f) {
                const float fa = (static_cast<float>(f) - .5f * static_cast<float>(toes[k] - 1)) * .55f;
                B.add(sideName(("digit" + std::to_string(k) + std::to_string(f)).c_str(), side).c_str(), hand,
                      {sx * .035f * dm::cos(fa), -.005f, .035f * dm::sin(fa) + .01f}, .008f, {1, 1, 1},
                      BodyPart::Hand, Role::Belly);
            }
        }
    out.skel.finalize();
    out.an.boneBlendK = .01f;
    out.an.muscleBlendK = .03f;
    out.an.skinBlendK = .05f;
    out.an.boneRadiusScale = .6f;
    out.an.sagAmp = 0;
    out.an.detailAmp = .002f;
    out.an.detailFreq = 30;
    out.an.scaleAmp = 0;
    out.roughness = .25f; // wet skin
}

void buildFish(Built& out, Rng& rng, float phase) {
    Builder B{out};
    const int n = 8;
    const float len = rng.range(1.1f, 1.3f), girth = rng.range(.9f, 1.1f);
    const float radius[n] = {.075f, .115f, .135f, .13f, .11f, .08f, .05f, .03f};
    std::vector<int> spine(n);
    Vec3 prev{0, 0, 0};
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n - 1);
        const Vec3 p{.12f * t * t * dm::sin(kTwoPi * (t * .8f - phase)), 0, len * (.5f - t)};
        spine[static_cast<std::size_t>(i)] =
            B.add(("spine" + std::to_string(i)).c_str(), i == 0 ? -1 : spine[static_cast<std::size_t>(i - 1)],
                  i == 0 ? p : p - prev, radius[i] * girth, {.62f, 1, 1.3f},
                  i == 0 ? BodyPart::Head : (i < 6 ? BodyPart::Torso : BodyPart::Tail), i == 0 ? Role::Head : Role::Body);
        prev = p;
    }
    B.add("belly", spine[2], {0, -.03f, -.04f}, .1f * girth, {.6f, .8f, 1.6f}, BodyPart::Torso, Role::Belly, false);
    const float beat = .09f * dm::sin(kTwoPi * (.8f - phase));
    B.add("caudalUp", spine[7], {beat * .5f, .07f, -.09f}, .085f, {.17f, 1.1f, .75f}, BodyPart::Fin, Role::Fin, false);
    B.add("caudalDown", spine[7], {beat * .5f, -.07f, -.09f}, .085f, {.17f, 1.1f, .75f}, BodyPart::Fin, Role::Fin, false);
    B.add("dorsal", spine[3], {0, .12f, -.03f}, .06f, {.17f, .9f, 1.7f}, BodyPart::Fin, Role::Fin, false);
    B.add("anal", spine[5], {0, -.07f, .02f}, .045f, {.17f, .8f, 1.5f}, BodyPart::Fin, Role::Fin, false);
    for (int side : {-1, 1})
        B.add(sideName("pectoral", side).c_str(), spine[1], {static_cast<float>(side) * .09f, -.05f, -.06f}, .05f,
              {1.f, .18f, 1.2f}, BodyPart::Fin, Role::Fin, false);
    out.skel.finalize();
    out.an.boneBlendK = .008f;
    out.an.muscleBlendK = .03f;
    out.an.skinBlendK = .05f;
    out.an.boneRadiusScale = .6f;
    out.an.sagAmp = 0;
    out.an.detailAmp = .0015f;
    out.an.detailFreq = 30;
    out.an.scaleAmp = .0012f; // fish scales
    out.an.scaleFreq = 55;
    out.roughness = .2f;
}

// ---------------------------------------------------------------------------
// 3. color: nearest joint -> role -> palette

Vec3 closestOnTriangle(Vec3 p, Vec3 a, Vec3 b, Vec3 c) {
    const Vec3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const Vec3 bp = p - b;
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const Vec3 cp = p - c;
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const float den = 1.f / (va + vb + vc);
    return a + ab * (vb * den) + ac * (vc * den);
}

float primDistance(const Skeleton::Prim& pr, Vec3 p) {
    if (pr.capsule) {
        const Vec3 ba = pr.b - pr.a;
        const float t = clampf(dot(p - pr.a, ba) / std::max(1e-12f, dot(ba, ba)), 0, 1);
        return length(p - (pr.a + ba * t)) - (pr.ra + (pr.rb - pr.ra) * t);
    }
    const Vec3 rr = pr.ell * pr.ra;
    const Vec3 q{(p.x - pr.a.x) / rr.x, (p.y - pr.a.y) / rr.y, (p.z - pr.a.z) / rr.z};
    return (length(q) - 1.f) * std::min(rr.x, std::min(rr.y, rr.z));
}

struct Palette3 {
    Vec3 body, belly, head, ear, eye, claw, membrane, leg, abdomen, gill, fin, fang;
};

Palette3 paletteFor(CaveCreatureKind k, Rng& rng) {
    const float v = rng.range(.85f, 1.15f), h = rng.range(-.04f, .04f);
    const auto tint = [&](Vec3 c) { return clamp3(Vec3{c.x * v + h, c.y * v, c.z * v - h}); };
    Palette3 p{};
    switch (k) {
    case CaveCreatureKind::Bat:
        p.body = tint({.33f, .23f, .16f}); p.belly = tint({.47f, .37f, .27f}); p.head = tint({.28f, .2f, .15f});
        p.ear = tint({.2f, .15f, .13f}); p.membrane = tint({.17f, .13f, .12f}); p.leg = p.membrane;
        p.eye = {.02f, .02f, .02f}; p.claw = {.09f, .08f, .07f};
        break;
    case CaveCreatureKind::Spider:
        p.body = tint({.45f, .32f, .19f}); p.abdomen = tint({.38f, .3f, .22f}); p.leg = tint({.58f, .45f, .3f});
        p.eye = {.03f, .03f, .03f}; p.claw = {.18f, .12f, .08f}; p.fang = {.1f, .05f, .03f};
        p.head = p.body; p.belly = p.abdomen;
        break;
    case CaveCreatureKind::Olm:
        p.body = tint({.66f, .5f, .47f}); p.belly = tint({.74f, .6f, .55f}); p.head = p.body;
        p.gill = {.75f, .16f, .17f}; p.fin = tint({.72f, .58f, .55f});
        break;
    case CaveCreatureKind::CaveFish:
        p.body = tint({.62f, .57f, .56f}); p.belly = tint({.76f, .72f, .69f}); p.head = tint({.66f, .56f, .55f});
        p.fin = tint({.72f, .67f, .66f}); p.gill = {.75f, .45f, .45f};
        break;
    }
    return p;
}

void colorize(MeshData& mesh, const Built& b, CaveCreatureKind kind, Rng& rng, unsigned seed) {
    const Palette3 pal = paletteFor(kind, rng);
    const auto& prims = b.skel.prims();
    const fuhglgraphics::math::Noise noise(seed * 2246822519u + 3u);
    for (std::size_t i = 0; i < mesh.vertexCount(); ++i) {
        const Vec3 p = vpos(mesh, i);
        float best = 1e9f;
        int node = 0;
        for (const auto& pr : prims) {
            if (pr.carve) continue;
            const float d = primDistance(pr, p);
            if (d < best) { best = d; node = pr.node; }
        }
        Vec3 membraneN{0, 0, 0};
        Role role = node >= 0 && static_cast<std::size_t>(node) < b.roles.size() ? b.roles[static_cast<std::size_t>(node)]
                                                                                  : Role::Body;
        for (const auto& m : b.skel.membranes) {
            const Vec3 o = b.skel.worldPos(m.ring[0]);
            for (std::size_t k = 1; k + 1 < m.ring.size(); ++k) {
                const Vec3 q = closestOnTriangle(p, o, b.skel.worldPos(m.ring[k]), b.skel.worldPos(m.ring[k + 1]));
                if (length(p - q) - m.halfThickness < best - .01f) {
                    best = length(p - q);
                    role = Role::Membrane;
                    membraneN = safeNormalize(cross(b.skel.worldPos(m.ring[k]) - o, b.skel.worldPos(m.ring[k + 1]) - o));
                }
            }
        }
        const float n1 = noise.fbm3(p.x * 9.f, p.y * 9.f, p.z * 9.f, 3);  // blotches
        const float n2 = noise.fbm3(p.x * 60.f, p.y * 60.f, p.z * 60.f, 2); // hair / grain
        Vec3 nrm = vnrm(mesh, i);
        if (role == Role::Membrane && length(membraneN) > .5f) {
            // flat wing skin: the sheet's plane normal on its side (no voxel terraces)
            nrm = dot(nrm, membraneN) < 0 ? membraneN * -1.f : membraneN;
            float* v = &mesh.vertices[i * MeshData::kFloatsPerVertex + 3];
            v[0] = nrm.x; v[1] = nrm.y; v[2] = nrm.z;
        }
        Vec3 c;
        switch (role) {
        case Role::Belly: c = pal.belly; break;
        case Role::Head: c = pal.head; break;
        case Role::Ear: c = pal.ear; break;
        case Role::Eye: c = pal.eye; break;
        case Role::Claw: c = pal.claw; break;
        case Role::Fang: c = pal.fang; break;
        case Role::Membrane: c = pal.membrane * (.85f + .3f * smooth01(-.4f, .4f, n1)); break;
        case Role::Leg: c = pal.leg; break;
        case Role::Abdomen: c = pal.abdomen; break;
        case Role::Gill: c = pal.gill * (.85f + .3f * smooth01(-.5f, .5f, n2)); break;
        case Role::Fin: c = pal.fin; break;
        case Role::Body: default: c = pal.body; break;
        }
        // countershading on fur / skin / cuticle: lighter underneath
        if (role == Role::Body || role == Role::Head || role == Role::Abdomen)
            c = mix3(c, pal.belly, .55f * smooth01(.1f, -.7f, nrm.y));
        switch (kind) {
        case CaveCreatureKind::Bat:
            if (role == Role::Body || role == Role::Head || role == Role::Belly) c = c * (.82f + .36f * smooth01(-.5f, .5f, n2)); // fur
            break;
        case CaveCreatureKind::Spider:
            if (role == Role::Leg) {
                // dark bands at the leg joints
                float band = 0;
                for (const auto& pr : prims)
                    if (pr.capsule && b.roles[static_cast<std::size_t>(pr.node)] == Role::Leg)
                        band = std::max(band, 1.f - smooth01(.0f, .035f, length(p - pr.a) - pr.ra));
                c = c * (1.f - .45f * band);
            }
            if (role == Role::Abdomen) {
                // chevrons along the back, fine speckles
                const float zz = p.z * 14.f + std::fabs(p.x) * 10.f;
                const float chev = smooth01(.55f, .8f, .5f + .5f * dm::sin(zz)) * smooth01(-.2f, .5f, nrm.y);
                c = c * (1.f - .4f * chev) * (.9f + .2f * smooth01(-.4f, .4f, n2));
            }
            if (role == Role::Body) c = c * (.88f + .24f * smooth01(-.4f, .4f, n1));
            break;
        case CaveCreatureKind::Olm:
            if (role != Role::Gill) {
                c = c * (.93f + .1f * smooth01(-.5f, .5f, n1));
                // faint pink blood vessels show through on the flanks, vestigial eye spots
                c = mix3(c, Vec3{.9f, .55f, .55f}, .15f * smooth01(.3f, .6f, n2));
            }
            if (b.skel.nodes.size() > 1) {
                const Vec3 headP = b.skel.worldPos(1);
                for (int s : {-1, 1}) {
                    const Vec3 eye = headP + Vec3{static_cast<float>(s) * .07f, .03f, .04f};
                    c = mix3(c, Vec3{.55f, .4f, .42f}, .6f * smooth01(.03f, .012f, length(p - eye)));
                }
            }
            break;
        case CaveCreatureKind::CaveFish:
            c = c * (.94f + .08f * smooth01(-.5f, .5f, n2));
            if (role == Role::Fin) c = mix3(c, Vec3{1, 1, 1}, .25f * smooth01(-.3f, .3f, n1));
            break;
        }
        // curvature shade of extractSurface(): full on fur and cuticle, softened on wet
        // skin, none on the thin wing skin (its creases are voxel steps, not anatomy)
        const Vec3 shade = vcol(mesh, i);
        float keep = 1.f;
        if (role == Role::Membrane) keep = 0.f;
        else if (kind == CaveCreatureKind::Olm || kind == CaveCreatureKind::CaveFish) keep = .45f;
        setCol(mesh, i, clamp3(mul(c, mix3(Vec3{1, 1, 1}, shade, keep))));
    }
}

bool validCreature(const CaveCreatureParams& p) {
    return static_cast<int>(p.kind) >= 0 && static_cast<int>(p.kind) < kCaveCreatureKindCount &&
           inRange(p.scale, .25f, 6) && inRange(p.phase, 0, 1) && p.resolution >= 32 && p.resolution <= 320 &&
           static_cast<int>(p.pose) >= 0 && static_cast<int>(p.pose) <= 2;
}

} // namespace

const char* caveCreatureKindName(CaveCreatureKind kind) {
    switch (kind) {
    case CaveCreatureKind::Bat: return "bat";
    case CaveCreatureKind::Spider: return "spider";
    case CaveCreatureKind::Olm: return "olm";
    case CaveCreatureKind::CaveFish: return "cave_fish";
    }
    return "unknown";
}

bool generateCaveCreature(const CaveCreatureParams& params, CaveCreature& out, std::string* err) {
    if (!validCreature(params)) return fail(err, "invalid cave creature parameters");
    out = CaveCreature{};
    out.kind = params.kind;
    out.pose = params.pose == CaveCreaturePose::Default && params.kind == CaveCreatureKind::Bat
                   ? CaveCreaturePose::Flying
                   : params.pose;
    Rng rng(params.seed * 0x51ED27u + static_cast<unsigned>(params.kind) * 977u + 5u);
    Built b;
    b.an.seed = params.seed;
    switch (params.kind) {
    case CaveCreatureKind::Bat: buildBat(b, rng, params.phase, out.pose == CaveCreaturePose::Roosting); break;
    case CaveCreatureKind::Spider: buildSpider(b, rng, params.phase); break;
    case CaveCreatureKind::Olm: buildOlm(b, rng, params.phase); break;
    case CaveCreatureKind::CaveFish: buildFish(b, rng, params.phase); break;
    }
    // 2. bone / muscle / skin layers over the joints, meshed
    SurfaceMasks surf = extractSurface(b.skel, b.an, params.resolution, {1, 1, 1});
    if (surf.mesh.indices.empty()) return fail(err, "cave creature surface is empty");
    // 3. color
    colorize(surf.mesh, b, params.kind, rng, params.seed);
    // model (decimeters) -> meters, origin, roosting bats hang head down
    out.modelScale = .1f * params.scale;
    const float s = out.modelScale;
    MeshData& m = surf.mesh;
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (std::size_t i = 0; i < m.vertexCount(); ++i) {
        float* v = &m.vertices[i * MeshData::kFloatsPerVertex];
        Vec3 p = (Vec3{v[0], v[1], v[2]} - b.origin) * s;
        Vec3 n{v[3], v[4], v[5]};
        if (b.flipHanging) { // model +Z (head) -> world -Y, model +Y (back) -> world +Z
            p = {p.x, -p.z, p.y};
            n = {n.x, -n.z, n.y};
        }
        v[0] = p.x; v[1] = p.y; v[2] = p.z;
        v[3] = n.x; v[4] = n.y; v[5] = n.z;
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    out.mesh = std::move(m);
    out.skeleton = std::move(b.skel);
    out.roughness = b.roughness;
    out.boundsMin = lo;
    out.boundsMax = hi;
    std::uint64_t h = kFnvBasis;
    h = fnvU(h, kCaveFaunaGeneratorVersion);
    h = fnvU(h, static_cast<std::uint32_t>(out.kind));
    h = fnvU(h, static_cast<std::uint32_t>(out.pose));
    h = fnvMesh(h, out.mesh);
    out.contentHash = h;
    return true;
}

bool generatePlacedCreature(const CaveCreaturePlacement& pl, int resolution, CaveCreature& out, std::string* err) {
    CaveCreatureParams p;
    p.kind = pl.kind;
    p.seed = pl.seed;
    p.scale = pl.scale;
    p.pose = pl.pose;
    p.phase = hash01(pl.seed * 31u + 7u);
    p.resolution = resolution;
    return generateCaveCreature(p, out, err);
}

// ---------------------------------------------------------------------------
// placement

bool populateCave(const CaveLevel& level, const CaveFaunaParams& fp, std::vector<CaveCreaturePlacement>& out,
                  std::string* err) {
    if (!inRange(fp.density, 0, 1) || !inRange(fp.bats, 0, 2) || !inRange(fp.spiders, 0, 2) || !inRange(fp.olms, 0, 2) ||
        !inRange(fp.fish, 0, 2) || !inRange(fp.scale, .25f, 6))
        return fail(err, "invalid cave fauna parameters");
    out.clear();
    if (level.chambers.empty() || level.floor.indices.empty()) return fail(err, "cave level has no chambers");
    TriangleGrid rock, ground;
    rock.build({&level.rock, &level.formations}, 1.5f);
    ground.build({&level.floor, &level.stones}, 1.f);
    Rng rng(fp.seed * 0x9E37u + 17u);
    unsigned nextSeed = fp.seed * 1000u + 1u;

    const auto clear = [&](Vec3 p, float r) {
        for (const auto& pr : level.props) {
            const Vec3 d = pr.position - p;
            if (d.x * d.x + d.z * d.z < (r + .5f) * (r + .5f) && std::fabs(d.y) < 2.5f) return false;
        }
        for (const auto& c : out)
            if (length(c.position - p) < r + .12f * c.scale) return false;
        return true;
    };
    const auto put = [&](CaveCreatureKind k, CaveCreaturePose pose, Vec3 pos, float yaw, float scale, unsigned ch) {
        CaveCreaturePlacement c;
        c.kind = k;
        c.pose = pose;
        c.seed = nextSeed++;
        c.scale = scale;
        c.position = pos;
        c.yaw = yaw;
        c.chamber = ch;
        out.push_back(c);
    };
    const auto count = [&](float mean) {
        const float x = mean * rng.range(.4f, 1.6f);
        int n = static_cast<int>(x);
        if (rng.unit() < x - static_cast<float>(n)) ++n;
        return n;
    };

    for (std::size_t ci = 0; ci < level.chambers.size(); ++ci) {
        const CaveChamber& ch = level.chambers[ci];
        const unsigned id = static_cast<unsigned>(ci);
        // bats: colonies under a ceiling, else a few flying
        const int colonies = count(fp.density * fp.bats * .9f);
        for (int c = 0; c < colonies; ++c) {
            for (int attempt = 0; attempt < 6; ++attempt) {
                const float a = rng.range(0, kTwoPi), r = ch.radius * rng.range(0, .7f);
                const Vec3 base = ch.center + Vec3{r * dm::cos(a), 1.f, r * dm::sin(a)};
                float t;
                Vec3 nrm;
                if (rock.raycast(base, {0, 1, 0}, 14.f, t, nrm)) {
                    const int n = 2 + static_cast<int>(rng.index(5));
                    for (int k = 0; k < n; ++k) {
                        const Vec3 q = base + Vec3{rng.range(-.5f, .5f), 0, rng.range(-.5f, .5f)} * fp.scale;
                        float tq;
                        Vec3 nq;
                        if (!rock.raycast(q, {0, 1, 0}, 14.f, tq, nq)) continue;
                        const Vec3 hang = q + Vec3{0, tq - .005f, 0};
                        const float sc = fp.scale * rng.range(.9f, 1.15f);
                        if (!clear(hang, .1f * sc)) continue;
                        put(CaveCreatureKind::Bat, CaveCreaturePose::Roosting, hang, rng.range(0, kTwoPi), sc, id);
                    }
                } else {
                    const int n = 1 + static_cast<int>(rng.index(2));
                    for (int k = 0; k < n; ++k) {
                        const float sc = fp.scale * rng.range(.9f, 1.15f);
                        const Vec3 q = base + Vec3{rng.range(-1.5f, 1.5f), rng.range(1.f, 2.2f), rng.range(-1.5f, 1.5f)};
                        if (!clear(q, .25f * sc)) continue;
                        put(CaveCreatureKind::Bat, CaveCreaturePose::Flying, q, rng.range(0, kTwoPi), sc, id);
                    }
                }
                break;
            }
        }
        // spiders: on the floor towards the walls
        const int spiders = count(fp.density * fp.spiders * 1.2f);
        for (int s = 0; s < spiders; ++s) {
            for (int attempt = 0; attempt < 8; ++attempt) {
                const float a = rng.range(0, kTwoPi), r = ch.radius * rng.range(.45f, .9f);
                const Vec3 top = ch.center + Vec3{r * dm::cos(a), 3.f, r * dm::sin(a)};
                float t;
                Vec3 nrm;
                if (!ground.raycast(top, {0, -1, 0}, 8.f, t, nrm)) continue;
                if (std::fabs(nrm.y) < .75f) continue;
                const Vec3 pos = top - Vec3{0, t, 0};
                const float sc = fp.scale * rng.range(.8f, 1.3f);
                bool wet = false;
                for (const auto& pu : level.puddles) {
                    const Vec3 d = pu.center - pos;
                    if (d.x * d.x + d.z * d.z < (pu.radius + .2f) * (pu.radius + .2f)) wet = true;
                }
                for (const auto& st : level.streams)
                    for (std::size_t k = 0; k < st.path.size(); ++k) {
                        const Vec3 d = st.path[k] - pos;
                        const float w = st.width[k] * .5f + .3f;
                        if (d.x * d.x + d.z * d.z < w * w) wet = true;
                    }
                if (wet || !clear(pos, .15f * sc)) continue;
                put(CaveCreatureKind::Spider, CaveCreaturePose::Default, pos, rng.range(0, kTwoPi), sc, id);
                break;
            }
        }
    }
    // olms: in pools (just under the surface)
    for (const auto& pu : level.puddles) {
        if (pu.radius < .7f || pu.depth < .12f) continue;
        if (rng.unit() > fp.density * fp.olms * .6f) continue;
        const int n = 1 + static_cast<int>(rng.unit() < .4f);
        for (int k = 0; k < n; ++k) {
            const float a = rng.range(0, kTwoPi), r = pu.radius * rng.range(0, .5f);
            const float sc = fp.scale * rng.range(.85f, 1.1f);
            const Vec3 pos = pu.center + Vec3{r * dm::cos(a), -.005f * sc, r * dm::sin(a)};
            if (!clear(pos, .2f * sc)) continue;
            put(CaveCreatureKind::Olm, CaveCreaturePose::Default, pos, rng.range(0, kTwoPi), sc, pu.chamber);
        }
    }
    // stream: fish face upstream, a few olms on the bed
    for (const auto& st : level.streams) {
        float acc = 0;
        for (std::size_t k = 1; k + 1 < st.path.size(); ++k) {
            acc += length(st.path[k] - st.path[k - 1]);
            if (acc < 2.5f) continue;
            acc = 0;
            const Vec3 dir = safeNormalize(st.path[k + 1] - st.path[k - 1], {0, 0, 1});
            if (std::fabs(dir.y) > .25f) continue; // not in cascades
            const Vec3 side = safeNormalize(cross(dir, Vec3{0, 1, 0}), {1, 0, 0});
            const unsigned ch = st.chambers.empty() ? 0u : st.chambers[std::min(st.chambers.size() - 1, k * st.chambers.size() / st.path.size())];
            if (rng.unit() < fp.density * fp.fish * .55f) {
                const float sc = fp.scale * rng.range(.8f, 1.2f);
                const Vec3 pos = st.path[k] + side * (rng.range(-.25f, .25f) * st.width[k]) - Vec3{0, .006f * sc, 0};
                if (clear(pos, .12f * sc))
                    put(CaveCreatureKind::CaveFish, CaveCreaturePose::Default, pos,
                        std::atan2(-dir.x, -dir.z) + rng.range(-.3f, .3f), sc, ch);
            } else if (rng.unit() < fp.density * fp.olms * .2f) {
                const float sc = fp.scale * rng.range(.85f, 1.1f);
                const Vec3 pos = st.path[k] + side * (rng.range(-.2f, .2f) * st.width[k]) - Vec3{0, .005f * sc, 0};
                if (clear(pos, .2f * sc))
                    put(CaveCreatureKind::Olm, CaveCreaturePose::Default, pos, std::atan2(dir.x, dir.z), sc, ch);
            }
        }
    }
    return true;
}

} // namespace fuhglgraphics::procedural
