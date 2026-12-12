// PA-2c standalone antique (Greco-Roman) props: furniture, doors, tools, containers
// and lighting. CPU only; geometry primitives in prop_builder_internal.hpp.
#include "fuhglgraphics/procedural/period_props.hpp"
#include "period_props_common.hpp"

#include <cstdio>
#include <cstring>

namespace fuhglgraphics::procedural {
namespace {
using namespace propgen;
using fuhgl::math::Vec2;
using fuhgl::math::Vec3;
using fuhgl::math::lerp;
using fuhgl::render::MeshData;
namespace dm = fuhglgraphics::math::dmath;
using M = PropMaterial;
using K = AntiquePropKind;

const Vec3 kBlackGlaze{.16f, .13f, .12f};
const Vec3 kPurple{.55f, .22f, .32f};

/// Lion-paw foot standing on y = 0: a bulbous pad with three toes.
void paw(Builder& b, M m, Vec3 c, float r, Vec3 front, unsigned salt) {
    b.turned(m, c, c + Vec3{0, r * 1.6f, 0}, b.fine() ? std::vector<Vec2>{{0, r * .9f}, {.25f, r}, {.6f, r * .8f}, {1, r * .55f}}
                                                    : std::vector<Vec2>{{0, r}, {1, r * .6f}}, b.rs(2), salt);
    if (b.fine()) for (int k = -1; k <= 1; ++k) {
        const Vec3 side = fuhgl::math::normalize(fuhgl::math::cross(Vec3{0, 1, 0}, front));
        b.stud(m, c + front * (r * .75f) + side * (k * r * .45f) + Vec3{0, r * .37f, 0}, fuhgl::math::normalize(front + Vec3{0, .4f, 0}), r * .38f, salt);
    }
}

/// Greek key (meander) band of thin raised strips on a z-facing surface (LOD 0 only).
void meander(Builder& b, M m, Vec3 left, float length, float h, float face, unsigned salt) {
    if (!b.fine()) return;
    const float bevel = b.bevel;
    b.bevel = 0;
    const int n = std::max(2, static_cast<int>(length / (h * 1.1f)));
    const float w = length / n, t = h * .14f, z = left.z + face * .0015f;
    b.box(m, {left.x + length * .5f, left.y + h * .5f - t * .5f, z}, {length * .5f, t * .5f, .0015f}, salt);
    b.box(m, {left.x + length * .5f, left.y - h * .5f + t * .5f, z}, {length * .5f, t * .5f, .0015f}, salt);
    for (int i = 0; i < n; ++i) {
        const float x0 = left.x + w * i + t;
        // Hook: up stroke, top arm, short down stroke, inner arm.
        b.box(m, {x0, left.y, z}, {t * .5f, h * .32f, .0015f}, salt);
        b.box(m, {x0 + w * .3f, left.y + h * .32f - t * .5f, z}, {w * .3f, t * .5f, .0015f}, salt);
        b.box(m, {x0 + w * .6f, left.y + h * .08f, z}, {t * .5f, h * .2f, .0015f}, salt);
        b.box(m, {x0 + w * .45f, left.y - h * .1f, z}, {w * .15f, t * .5f, .0015f}, salt);
    }
    b.bevel = bevel;
}

/// Small terracotta or bronze oil lamp (lucerna) with nozzle along `dir` (xz).
void oilLamp(Builder& b, M m, Vec3 base, float s, float dirAngle, unsigned salt, bool withFlame = true) {
    const Frame f = rotY(base, dirAngle);
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    b.lathe(m, f, b.mid() ? std::vector<Vec2>{{.0f, 0}, {.026f * s, 0}, {.036f * s, .008f * s}, {.046f * s, .02f * s}, {.042f * s, .03f * s},
                                              {.033f * s, .033f * s}, {.028f * s, .029f * s}, {.008f * s, .025f * s}}
                           : std::vector<Vec2>{{.04f * s, 0}, {.045f * s, .02f * s}, {.03f * s, .03f * s}},
            b.rs(2), salt, o);
    Frame nf; nf.o = f.point({0, .016f * s, 0}); nf.x = f.x; nf.y = f.z * -1.f; nf.z = {0, 1, 0};
    b.prism(m, nf, {{.02f * s, -.017f * s}, {.055f * s, -.013f * s}, {.07f * s, -.011f * s}, {.077f * s, -.004f * s},
                    {.077f * s, .004f * s}, {.07f * s, .011f * s}, {.055f * s, .013f * s}, {.02f * s, .017f * s}}, .011f * s, salt);
    if (b.fine()) {
        Frame ring; ring.o = f.point({-.05f * s, .028f * s, 0}); ring.x = f.x; ring.z = {0, 1, 0};
        ring.y = fuhgl::math::cross(ring.z, ring.x);
        b.torus(m, ring, .014f * s, .0035f * s, 10, 4, salt);
        // Relief rosette on the discus and a dark filling hole.
        for (int k = 0; k < 6; ++k) {
            const float a = kTwoPi * k / 6.f;
            b.stud(m, f.point({.018f * s * dm::cos(a), .027f * s, .018f * s * dm::sin(a)}), {0, 1, 0}, .004f * s, salt);
        }
        b.dye = kBlackGlaze;
        b.cyl(m, f.point({0, .0255f * s, 0}), f.point({0, .0262f * s, 0}), .006f * s, .006f * s, 8, salt);
        b.cyl(m, f.point({.068f * s, .0265f * s, 0}), f.point({.068f * s, .0272f * s, 0}), .005f * s, .005f * s, 8, salt);
        b.dye = {1, 1, 1};
    }
    if (withFlame) b.flame(f.point({.068f * s, .027f * s, 0}), .045f * s);
}

// ---------------------------------------------------------------- furniture
void klismos(Builder& b) {
    const float W = b.v(.5f, .08f), D = b.v(.46f, .08f), Hs = b.v(.45f, .05f), Hb = b.v(.86f, .05f), r = .018f;
    // Saber legs: front ones splay forward, back ones sweep back and rise into the stiles.
    for (float sx : {-1.f, 1.f}) {
        const float x = sx * (W * .5f - .03f);
        std::vector<Vec3> front, back;
        const int n = b.fine() ? 10 : b.mid() ? 5 : 2;
        for (int i = 0; i <= n; ++i) {
            const float t = static_cast<float>(i) / n;
            front.push_back({x, Hs - .03f - (Hs - .03f - .01f - r) * t, D * .5f - .03f + .14f * t * t});
            back.push_back({x, Hs - .03f - (Hs - .03f - .01f - r) * t, -D * .5f + .03f - .14f * t * t});
        }
        b.tube(M::Wood, front, {r * 1.1f, r * .8f}, b.rs(2), 1);
        b.tube(M::Wood, back, {r * 1.1f, r * .8f}, b.rs(2), 2);
        for (float z : {D * .5f + .11f, -D * .5f - .11f}) b.box(M::Bronze, {x, .006f, z}, {.016f, .006f, .02f}, 3);
        // Back stile curving backwards to the top rail.
        std::vector<Vec3> stile;
        for (int i = 0; i <= n; ++i) {
            const float t = static_cast<float>(i) / n;
            stile.push_back({x, Hs - .03f + (Hb - Hs + .03f) * t, -D * .5f + .03f - .1f * t * t});
        }
        b.tube(M::Wood, stile, {r, r * .9f}, b.rs(2), 2);
    }
    // Seat frame with a cushion.
    for (float s : {-1.f, 1.f}) {
        b.box(M::Wood, {0, Hs - .03f, s * (D * .5f - .03f)}, {W * .5f - .01f, .025f, .02f}, 4);
        b.box(M::Wood, {s * (W * .5f - .03f), Hs - .03f, 0}, {.02f, .025f, D * .5f - .01f}, 4);
    }
    b.bevel = 3;
    b.dye = kPurple;
    b.box(M::Cloth, {0, Hs + .02f, .005f}, {W * .5f - .005f, .03f, D * .5f}, 5);
    b.bevel = 1;
    b.dye = {1, 1, 1};
    if (b.fine()) {
        // Woven thong seat visible at the front, tassels at the cushion corners.
        for (int k = 0; k < 7; ++k)
            b.box(M::Leather, {-W * .5f + .05f + k * (W - .1f) / 6.f, Hs - .004f, 0}, {.012f, .003f, D * .5f - .02f}, 6);
        b.dye = {.85f, .7f, .3f};
        for (float sx : {-1.f, 1.f}) b.cyl(M::Cloth, {sx * (W * .5f - .01f), Hs + .01f, D * .5f}, {sx * (W * .5f - .01f), Hs - .04f, D * .5f + .01f}, .008f, .002f, 6, 7);
        b.dye = {1, 1, 1};
    }
    // Wide concave back board between the stiles, built from short segments on an arc.
    const int segs = b.fine() ? 9 : b.mid() ? 5 : 1;
    const float Rb = .55f, span = (W - .02f) / Rb, zc = -D * .5f - .07f + Rb;
    for (int i = 0; i < segs; ++i) {
        const float a = -span * .5f + span * (i + .5f) / segs;
        const Vec3 c{Rb * dm::sin(a), Hb - .06f, zc - Rb * dm::cos(a)};
        b.obox(M::Wood, rotY(c, -a), {Rb * span / segs * .5f + .002f, .075f, .012f}, 8);
        if (b.fine()) {
            b.dye = {.6f, .25f, .15f};
            b.obox(M::Wood, rotY(c + Vec3{0, 0, .003f}, -a), {Rb * span / segs * .5f + .002f, .012f, .012f}, 9);
            b.dye = {1, 1, 1};
        }
    }
    b.socket("seat", {0, Hs + .05f, 0}, {0, 1, 0});
}

void sellaCurulis(Builder& b) {
    const float W = b.v(.56f, .08f), D = b.v(.5f, .08f), H = b.v(.46f, .06f);
    for (float sx : {-1.f, 1.f}) {
        const float x = sx * W * .5f;
        // Floor runner with turned paw ends; two crossing curved legs.
        b.box(M::Bronze, {x, .02f, 0}, {.022f, .02f, D * .5f + .02f}, 1);
        if (b.mid()) for (float sz : {-1.f, 1.f}) paw(b, M::Bronze, {x, 0, sz * (D * .5f + .04f)}, .022f, {0, 0, sz}, 2);
        for (float s : {-1.f, 1.f}) {
            std::vector<Vec3> leg;
            const int n = b.fine() ? 12 : b.mid() ? 6 : 2;
            for (int i = 0; i <= n; ++i) {
                const float t = static_cast<float>(i) / n;
                leg.push_back({x, .04f + (H - .07f) * t, s * (D * .5f - .02f) * (1.f - 2.f * t) + s * .07f * dm::sin(kPi * t)});
            }
            b.tube(M::Bronze, leg, {.018f, .015f, .018f}, b.rs(2), 3);
            if (b.fine()) {
                b.dye = {1.05f, 1.f, .9f};
                b.turned(M::Gold, leg.back(), leg.back() + Vec3{0, .035f, 0}, {{0, .016f}, {.4f, .022f}, {.7f, .014f}, {1, .018f}}, b.rs(2), 4);
                b.dye = {1, 1, 1};
            }
        }
        // Crossing boss.
        if (b.mid()) b.cyl(M::Gold, {x - sx * .03f, .04f + (H - .07f) * .5f, 0}, {x + sx * .03f, .04f + (H - .07f) * .5f, 0}, .03f, .03f, b.rs(2), 5);
        if (b.fine()) b.stud(M::Gold, {x + sx * .03f, .04f + (H - .07f) * .5f, 0}, {sx, 0, 0}, .02f, 5);
    }
    // Seat rails front/back and a sagging leather sling.
    for (float sz : {-1.f, 1.f}) {
        const float z = sz * (D * .5f - .02f);
        b.turned(M::Bronze, {-W * .5f - .03f, H - .03f, z}, {W * .5f + .03f, H - .03f, z},
                 b.fine() ? std::vector<Vec2>{{0, .02f}, {.05f, .026f}, {.1f, .016f}, {.9f, .016f}, {.95f, .026f}, {1, .02f}}
                          : std::vector<Vec2>{{0, .018f}, {1, .018f}}, b.rs(2), 6);
    }
    const int slats = b.fine() ? 6 : 1;
    for (int i = 0; i < slats; ++i) {
        const float t0 = static_cast<float>(i) / slats, t1 = static_cast<float>(i + 1) / slats;
        const float za = -D * .5f + .02f + (D - .04f) * t0, zb = -D * .5f + .02f + (D - .04f) * t1;
        const float sag = slats > 1 ? .025f * dm::sin(kPi * (t0 + t1) * .5f) : .012f;
        b.box(M::Leather, {0, H - .015f - sag, (za + zb) * .5f}, {W * .5f - .02f, .005f, (zb - za) * .5f + .001f}, 7);
    }
    if (b.fine()) {
        b.bevel = 3;
        b.dye = kPurple;
        b.box(M::Cloth, {0, H + .0f, 0}, {W * .5f - .03f, .018f, D * .5f - .05f}, 8);
        b.bevel = 1;
        b.dye = {.85f, .7f, .3f};
        for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
            b.cyl(M::Cloth, {sx * (W * .5f - .04f), H, sz * (D * .5f - .06f)}, {sx * (W * .5f - .02f), H - .06f, sz * (D * .5f - .04f)}, .007f, .002f, 6, 9);
        b.dye = {1, 1, 1};
    }
    b.socket("seat", {0, H + .02f, 0}, {0, 1, 0});
}

/// Turned leg with a bell, rings and a spindle (kline / armarium).
std::vector<Vec2> turnedLeg(const Builder& b, float r) {
    if (!b.fine()) return b.mid() ? std::vector<Vec2>{{0, r * .7f}, {.2f, r * 1.1f}, {.5f, r * .7f}, {1, r}} : std::vector<Vec2>{{0, r * .8f}, {1, r}};
    return {{0, r * .6f}, {.06f, r * .9f}, {.1f, r * .6f}, {.2f, r * 1.25f}, {.32f, r * .9f}, {.36f, r * 1.1f}, {.42f, r * .55f},
            {.55f, r * .75f}, {.6f, r * 1.3f}, {.66f, r * .75f}, {.75f, r * .9f}, {.8f, r * 1.15f}, {.86f, r * .8f}, {.94f, r}, {1, r * 1.05f}};
}

void kline(Builder& b) {
    const float L = b.v(1.95f, .08f), W = b.v(.85f, .08f), H = b.v(.48f, .06f), r = .035f;
    for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
        b.turned(M::Wood, {sx * (L * .5f - .06f), 0, sz * (W * .5f - .06f)}, {sx * (L * .5f - .06f), H - .07f, sz * (W * .5f - .06f)}, turnedLeg(b, r), b.rs(2), 1);
    for (float s : {-1.f, 1.f}) {
        b.box(M::Wood, {0, H - .05f, s * (W * .5f - .04f)}, {L * .5f - .02f, .05f, .03f}, 2);
        b.box(M::Wood, {s * (L * .5f - .04f), H - .05f, 0}, {.03f, .05f, W * .5f - .02f}, 2);
    }
    if (b.fine()) {
        // Inlaid bronze plaques on the front rail, meander on the long side.
        for (int k = 0; k < 4; ++k) b.box(M::Bronze, {-L * .3f + k * L * .2f, H - .05f, W * .5f - .008f}, {.06f, .03f, .002f}, 3);
        meander(b, M::Gold, {-L * .45f, H - .05f, W * .5f - .006f}, L * .12f, .05f, 1.f, 4);
    }
    b.bevel = 3;
    b.box(M::Cloth, {0, H + .05f, 0}, {L * .5f - .03f, .055f, W * .5f - .03f}, 5);
    b.dye = kPurple;
    if (b.mid()) b.box(M::Cloth, {.25f, H + .11f, .02f}, {L * .3f, .015f, W * .5f - .01f}, 6); // coverlet
    b.dye = {.85f, .72f, .45f};
    if (b.mid()) {
        // Bolster cushions against the headrest.
        b.turned(M::Cloth, {-L * .5f + .16f, H + .16f, -W * .5f + .1f}, {-L * .5f + .16f, H + .16f, W * .5f - .1f},
                 b.fine() ? std::vector<Vec2>{{0, .03f}, {.05f, .07f}, {.5f, .08f}, {.95f, .07f}, {1, .03f}} : std::vector<Vec2>{{0, .07f}, {1, .07f}}, b.rs(), 7);
    }
    b.dye = {1, 1, 1};
    b.bevel = 1;
    // Fulcrum: the scrolled headrest at the left end, with a bronze medallion.
    for (float sz : {-1.f, 1.f}) {
        const float z = sz * (W * .5f - .05f);
        if (b.fine()) {
            std::vector<Vec3> arm;
            for (int i = 0; i <= 10; ++i) {
                const float t = i / 10.f;
                arm.push_back({-L * .5f + .06f - .1f * t * t, H + .02f + .3f * t, z});
            }
            b.tube(M::Wood, arm, {.04f, .035f, .03f}, b.rs(2), 8);
            auto scroll = Builder::spiral({-L * .5f - .02f, H + .26f, z}, {1, 0, 0}, {0, 1, 0}, .06f, .015f, kPi * .1f, kTwoPi * .95f, 16);
            b.tube(M::Wood, scroll, {.03f}, b.rs(2), 8);
            b.cyl(M::Bronze, {-L * .5f - .02f, H + .26f, z - .035f}, {-L * .5f - .02f, H + .26f, z + .035f}, .035f, .035f, b.rs(), 9);
            b.stud(M::Gold, {-L * .5f - .02f, H + .26f, z + sz * .035f}, {0, 0, sz}, .025f, 10);
        } else if (b.mid()) {
            b.beam(M::Wood, {-L * .5f + .06f, H + .02f, z}, {-L * .5f - .04f, H + .3f, z}, .03f, .03f, 8);
        }
    }
    if (b.mid()) b.box(M::Wood, {-L * .5f + .02f, H + .2f, 0}, {.02f, .06f, W * .5f - .06f}, 11);
    b.socket("lie", {0, H + .12f, 0}, {0, 1, 0});
    b.socket("head", {-L * .5f + .25f, H + .2f, 0}, {1, 0, 0});
}

void tripodTable(Builder& b) {
    const float R = b.v(.38f, .1f), H = b.v(.7f, .06f), t = .04f;
    Builder::LatheOpts caps; caps.capStart = caps.capEnd = true;
    b.lathe(M::Marble, at({0, H - t, 0}), b.fine()
        ? std::vector<Vec2>{{R * .92f, 0}, {R * .97f, t * .1f}, {R, t * .35f}, {R * 1.01f, t * .55f}, {R, t * .8f}, {R * .97f, t}}
        : std::vector<Vec2>{{R, 0}, {R, t}}, b.fine() ? b.rs() * 2 : b.rs(), 1, caps);
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        // S-curved animal leg: knee out, ankle in, lion paw on the floor.
        std::vector<Vec3> leg;
        const int n = b.fine() ? 14 : b.mid() ? 6 : 2;
        for (int i = 0; i <= n; ++i) {
            const float s = static_cast<float>(i) / n;
            leg.push_back(d * (R * .55f + .09f * dm::sin(kPi * s * 1.4f) - .05f * s) + Vec3{0, H - t - (H - t - .045f) * s, 0});
        }
        b.tube(M::Bronze, leg, {.03f, .034f, .026f, .02f, .018f, .022f, .024f}, b.rs(2), 2);
        if (b.mid()) paw(b, M::Bronze, leg.back() - Vec3{0, .045f, 0} + d * .01f, .03f, d, 3);
        else b.cyl(M::Bronze, leg.back() - Vec3{0, .045f, 0}, leg.back(), .03f, .02f, b.rs(2), 3);
        if (b.fine()) {
            // Panther head at the knee, gold collar.
            b.turned(M::Bronze, leg[2] + Vec3{0, .02f, 0}, leg[2] + d * .07f + Vec3{0, .05f, 0}, {{0, .03f}, {.5f, .04f}, {.8f, .03f}, {1, .01f}}, b.rs(2), 4);
            b.torus(M::Gold, at(leg[5]), .024f, .006f, b.rs(2), 4, 5);
        }
    }
    if (b.mid()) {
        // Stretchers to a central vase-shaped post.
        b.turned(M::Bronze, {0, .2f, 0}, {0, H - t, 0}, b.fine()
            ? std::vector<Vec2>{{0, .03f}, {.1f, .045f}, {.25f, .02f}, {.6f, .018f}, {.8f, .03f}, {.95f, .05f}, {1, .055f}}
            : std::vector<Vec2>{{0, .03f}, {1, .04f}}, b.rs(2), 6);
        for (int k = 0; k < 3; ++k) {
            const float a = kTwoPi * k / 3.f + kPi * .5f;
            const Vec3 d{dm::cos(a), 0, dm::sin(a)};
            b.cyl(M::Bronze, Vec3{0, .24f, 0}, d * (R * .45f) + Vec3{0, .24f, 0}, .009f, .009f, 6, 7);
        }
    }
    if (b.fine()) {
        // Wine jug and cup on the table.
        b.lathe(M::Terracotta, at({R * .3f, H, -R * .2f}), {{0, 0}, {.04f, 0}, {.07f, .06f}, {.06f, .12f}, {.03f, .16f}, {.035f, .19f}, {.025f, .19f}, {.02f, .17f}, {0, .17f}}, b.rs(), 8);
        b.lathe(M::Bronze, at({-R * .35f, H, R * .1f}), {{0, 0}, {.025f, 0}, {.015f, .02f}, {.05f, .05f}, {.045f, .052f}, {.01f, .03f}, {0, .03f}}, b.rs(), 9);
    }
    b.cylindrical = true;
    b.socket("surface", {0, H, 0}, {0, 1, 0});
}

void throne(Builder& b) {
    const float W = b.v(.8f, .06f), D = b.v(.7f, .06f), Hs = b.v(.5f, .05f), Hb = b.v(1.25f, .06f);
    b.ashlar({0, .065f, 0}, {W * .5f + .06f, .06f, D * .5f + .08f}, .12f, W, 1); // plinth
    b.box(M::Marble, {0, .005f, 0}, {W * .5f + .07f, .005f, D * .5f + .09f}, 1);
    b.box(M::Marble, {0, .12f + (Hs - .17f) * .5f, -.02f}, {W * .5f - .07f, (Hs - .17f) * .5f, D * .5f - .04f}, 2);
    if (b.mid()) b.box(M::Marble, {0, Hs - .03f, 0}, {W * .5f, .03f, D * .5f}, 3);
    else b.box(M::Marble, {0, Hs - .03f, 0}, {W * .5f, .03f, D * .5f}, 3);
    // Side panels: arm with a volute and a lion-paw front leg.
    for (float sx : {-1.f, 1.f}) {
        Frame sf; sf.o = {sx * (W * .5f - .04f), 0, 0}; sf.x = {0, 0, 1}; sf.y = {0, 1, 0}; sf.z = {-1, 0, 0};
        b.prism(M::Marble, sf, {{-D * .5f, .12f}, {D * .5f - .04f, .12f}, {D * .5f, Hs + .12f}, {D * .5f - .05f, Hs + .24f},
                                {-D * .5f, Hs + .28f}}, .04f, 4);
        if (b.mid()) paw(b, M::Marble, {sx * (W * .5f - .04f), .12f, D * .5f - .02f}, .05f, {0, 0, 1}, 5);
        if (b.fine()) {
            auto vol = Builder::spiral({sx * (W * .5f - .04f), Hs + .17f, D * .5f - .02f}, {0, 0, 1}, {0, 1, 0}, .07f, .015f, kPi * .5f, kPi * 2.4f, 16);
            b.tube(M::Marble, vol, {.03f, .02f}, b.rs(2), 6);
            // Relief: winged griffin panel suggested by a sunken frame and a rosette.
            b.dye = {.85f, .84f, .82f};
            b.prism(M::Marble, Frame{{sx * (W * .5f + .001f), 0, 0}, {0, 0, 1}, {0, 1, 0}, {-1, 0, 0}},
                    {{-D * .35f, .22f}, {D * .3f, .22f}, {D * .3f, Hs + .08f}, {-D * .35f, Hs + .08f}}, .005f, 7);
            b.dye = {1, 1, 1};
            b.stud(M::Gold, {sx * (W * .5f + .007f), Hs * .5f + .15f, -.03f}, {sx, 0, 0}, .03f, 8);
        }
    }
    // Back slab with a rounded crest and a gilt band.
    Frame bf = at({0, 0, -D * .5f + .04f});
    Poly back;
    const int n = b.fine() ? 10 : 4;
    for (int i = 0; i <= n; ++i) {
        const float a = kPi * i / n;
        back.push_back({W * .5f * dm::cos(a), Hb - .1f + .1f * dm::sin(a)});
    }
    back.push_back({-W * .5f, Hs}); back.push_back({W * .5f, Hs});
    b.prism(M::Marble, bf, back, .04f, 9);
    if (b.fine()) {
        meander(b, M::Gold, {-W * .42f, Hb - .2f, -D * .5f + .08f}, W * .84f, .06f, 1.f, 10);
        b.stud(M::Gold, {0, Hb - .06f, -D * .5f + .08f}, {0, 0, 1}, .04f, 11);
    }
    // Purple cushion and a footstool.
    b.bevel = 3;
    b.dye = kPurple;
    b.box(M::Cloth, {0, Hs + .035f, .02f}, {W * .5f - .09f, .035f, D * .5f - .06f}, 12);
    b.dye = {1, 1, 1};
    b.bevel = 1;
    if (b.mid()) {
        b.box(M::Marble, {0, .17f, D * .5f + .2f}, {W * .35f, .05f, .12f}, 13);
        if (b.fine()) b.box(M::Gold, {0, .2f, D * .5f + .32f}, {W * .33f, .012f, .003f}, 14);
    }
    b.socket("seat", {0, Hs + .07f, .05f}, {0, 1, 0});
}

void armarium(Builder& b) {
    const float W = b.v(1.f, .08f), D = b.v(.45f, .08f), H = b.v(1.6f, .06f);
    const float y0 = .12f, y1 = H - .2f, fz = D * .5f;
    b.box(M::Wood, {0, (y0 + y1) * .5f, 0}, {W * .5f, (y1 - y0) * .5f, D * .5f}, 1);
    b.box(M::Wood, {0, y0 - .03f, .01f}, {W * .5f + .03f, .03f, D * .5f + .02f}, 2);
    for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
        b.turned(M::Wood, {sx * (W * .5f - .02f), 0, sz * (D * .5f - .02f)}, {sx * (W * .5f - .02f), y0 - .06f, sz * (D * .5f - .02f)},
                 b.mid() ? std::vector<Vec2>{{0, .03f}, {.3f, .045f}, {.7f, .03f}, {1, .04f}} : std::vector<Vec2>{{0, .035f}, {1, .035f}}, b.rs(2), 3);
    // Cornice and triangular pediment with acroteria.
    b.box(M::Wood, {0, y1 + .03f, .01f}, {W * .5f + .03f, .03f, D * .5f + .02f}, 4);
    b.prism(M::Wood, at({0, y1 + .06f, 0}), {{-W * .5f - .02f, 0}, {W * .5f + .02f, 0}, {0, .14f}}, D * .5f + .01f, 5);
    if (b.fine()) {
        b.dye = {.6f, .25f, .15f};
        b.prism(M::Wood, at({0, y1 + .08f, fz + .012f}), {{-W * .38f, 0}, {W * .38f, 0}, {0, .09f}}, .002f, 6);
        b.dye = {1, 1, 1};
        for (float x : {-W * .5f, 0.f, W * .5f})
            b.prism(M::Bronze, at({x, x == 0.f ? y1 + .2f : y1 + .06f, fz - .02f}), {{-.03f, 0}, {.03f, 0}, {.02f, .04f}, {0, .06f}, {-.02f, .04f}}, .01f, 7);
    }
    // Pilasters and two panelled doors with ring pulls.
    for (float sx : {-1.f, 1.f}) {
        b.box(M::Wood, {sx * (W * .5f - .03f), (y0 + y1) * .5f, fz + .01f}, {.03f, (y1 - y0) * .5f, .01f}, 8);
        if (b.fine()) {
            b.box(M::Wood, {sx * (W * .5f - .03f), y1 - .04f, fz + .02f}, {.04f, .02f, .015f}, 9);
            b.box(M::Wood, {sx * (W * .5f - .03f), y0 + .03f, fz + .02f}, {.04f, .02f, .015f}, 9);
            for (float dx : {-.012f, 0.f, .012f}) {
                b.dye = {.75f, .75f, .75f};
                b.box(M::Wood, {sx * (W * .5f - .03f) + dx, (y0 + y1) * .5f, fz + .0205f}, {.003f, (y1 - y0) * .5f - .08f, .001f}, 10);
                b.dye = {1, 1, 1};
            }
        }
        const float dx = sx * W * .24f, dw = W * .22f;
        b.box(M::Wood, {dx, (y0 + y1) * .5f, fz + .008f}, {dw, (y1 - y0) * .5f - .03f, .008f}, 11 + (sx > 0));
        if (b.mid()) for (float y : {y0 + (y1 - y0) * .28f, y0 + (y1 - y0) * .72f}) {
            b.box(M::Wood, {dx, y, fz + .018f}, {dw - .05f, (y1 - y0) * .18f, .006f}, 13 + (sx > 0));
            if (b.fine()) b.box(M::Wood, {dx, y, fz + .024f}, {dw - .08f, (y1 - y0) * .15f, .004f}, 15);
        }
        if (b.mid()) {
            b.stud(M::Bronze, {sx * .05f, (y0 + y1) * .5f, fz + .024f}, {0, 0, 1}, .015f, 16);
            b.torus(M::Bronze, rotX({sx * .05f, (y0 + y1) * .5f - .03f, fz + .03f}, kPi * .5f), .025f, .004f, b.rs(2), 4, 16);
        }
    }
    if (b.fine()) {
        // Scroll and jars on top of the cornice.
        b.lathe(M::Terracotta, at({-W * .3f, y1 + .06f, 0}), {{0, 0}, {.04f, 0}, {.07f, .08f}, {.04f, .15f}, {.03f, .17f}, {0, .17f}}, b.rs(), 17);
    }
    b.socket("interaction", {0, H * .5f, fz + .1f});
    b.socket("top", {0, y1 + .06f, 0}, {0, 1, 0});
}

// ---------------------------------------------------------------- doors
/// Bronze hinge pin (cardo) along a leaf's hinge edge at local x = r.
void cardo(Builder& b, float x, float H, float r) {
    b.cyl(M::Bronze, {x + r, .005f, 0}, {x + r, H, 0}, r, r, b.fine() ? 8 : 6, 30);
}

void panelDoor(Builder& b) {
    const float W = b.v(1.f, .06f), H = b.v(2.15f, .05f), jw = .14f, jd = .3f, lt = .05f;
    b.parts[0].name = "frame";
    for (float s : {-1.f, 1.f}) {
        const float x = s * (W * .5f + jw * .5f);
        b.box(M::Marble, {x, H * .5f, 0}, {jw * .5f, H * .5f, jd * .5f}, 1);
        b.collider({x, H * .5f, 0}, {jw * .5f, H * .5f, jd * .5f});
        if (b.fine()) {
            // Stepped fasciae on the jamb face and an ear (crossette) at the top.
            b.box(M::Marble, {x + s * .02f, H * .5f, jd * .5f + .01f}, {jw * .5f - .02f, H * .5f, .01f}, 2);
            b.box(M::Marble, {x + s * .035f, H * .5f, jd * .5f + .02f}, {jw * .5f - .035f, H * .5f, .01f}, 2);
            b.box(M::Marble, {x + s * .03f, H + .03f, jd * .5f + .015f}, {jw * .5f + .03f, .03f, .015f}, 3);
        }
    }
    b.box(M::Marble, {0, H + .07f, 0}, {W * .5f + jw, .07f, jd * .5f}, 4);
    b.collider({0, H + .07f, 0}, {W * .5f + jw, .07f, jd * .5f});
    if (b.mid()) {
        // Cornice on consoles (hyperthyron).
        b.box(M::Marble, {0, H + .2f, .02f}, {W * .5f + jw + .06f, .04f, jd * .5f + .06f}, 5);
        for (float s : {-1.f, 1.f}) b.box(M::Marble, {s * (W * .5f + jw - .03f), H + .1f, jd * .5f + .04f}, {.03f, .08f, .04f}, 6);
        if (b.fine()) {
            for (int k = 0; k < 9; ++k) b.box(M::Marble, {-W * .5f - jw + .08f + k * (W + 2.f * jw - .16f) / 8.f, H + .15f, jd * .5f + .05f}, {.02f, .015f, .02f}, 7);
            meander(b, M::Marble, {-W * .5f, H + .07f, jd * .5f}, W, .07f, 1.f, 8);
        }
    }
    b.box(M::Marble, {0, .012f, 0}, {W * .5f, .012f, jd * .5f}, 9);

    b.part("leaf", PropJoint::Hinge, {-W * .5f + .002f, 0, 0}, {0, 1, 0}, 0.f, 1.7f);
    const float w = W - .006f, hz = lt * .5f, x0 = -W * .5f + .002f;
    const float ly = .03f, lh = H - .035f;
    if (b.detail == 2) {
        b.box(M::Wood, {x0 + w * .5f, ly + lh * .5f, 0}, {w * .5f, lh * .5f, hz}, 10);
    } else {
        // Stiles, rails and raised panels (2 x 3), front and back.
        for (float x : {x0 + .06f, x0 + w - .06f}) b.box(M::Wood, {x, ly + lh * .5f, 0}, {.06f, lh * .5f, hz}, 10);
        for (int r = 0; r <= 3; ++r) b.box(M::Wood, {x0 + w * .5f, ly + .06f + r * (lh - .12f) / 3.f, 0}, {w * .5f - .12f, .06f, hz}, 11);
        b.box(M::Wood, {x0 + w * .5f, ly + lh * .5f, 0}, {.04f, lh * .5f - .12f, hz}, 11);
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 2; ++c) {
            const float cy = ly + .06f + (r + .5f) * (lh - .12f) / 3.f, cx = x0 + .12f + (c + .5f) * (w - .24f) * .5f + (c ? .02f : -.02f);
            const float px = (w - .24f) * .25f - .06f, py = (lh - .12f) / 6.f - .06f;
            b.box(M::Wood, {cx, cy, 0}, {px + .02f, py + .02f, hz * .6f}, 12 + r * 2 + c);
            if (b.fine()) for (float s : {-1.f, 1.f}) {
                b.box(M::Wood, {cx, cy, s * hz * .6f}, {px - .01f, py - .01f, .006f}, 12 + r * 2 + c);
                b.stud(M::Bronze, {cx, cy, s * (hz * .6f + .006f)}, {0, 0, s}, .016f, 20);
            }
        }
    }
    b.collider({x0 + w * .5f, ly + lh * .5f, 0}, {w * .5f, lh * .5f, hz + .02f});
    cardo(b, x0 - .002f, H, .012f);
    if (b.mid()) {
        // Bronze lion-head knocker on both faces and a lock plate.
        for (float s : {-1.f, 1.f}) {
            const Vec3 c{x0 + w - .2f, 1.1f, s * (hz + .004f)};
            b.cyl(M::Bronze, c - Vec3{0, 0, s * .004f}, c + Vec3{0, 0, s * .01f}, .05f, .045f, b.rs(2), 21);
            if (b.fine()) {
                b.stud(M::Bronze, c + Vec3{0, .005f, s * .01f}, {0, 0, s}, .03f, 21);
                b.stud(M::Bronze, c + Vec3{0, .03f, s * .008f}, {0, 0, s}, .012f, 21);
            }
            b.torus(M::Bronze, rotX(c + Vec3{0, -.05f, s * .016f}, kPi * .5f), .05f, .006f, b.rs(), 5, 22);
        }
        b.box(M::Bronze, {x0 + w - .2f, .92f, hz + .004f}, {.035f, .05f, .003f}, 23);
    }
    b.socket("handle_front", {x0 + w - .2f, 1.05f, hz + .06f});
    b.socket("handle_back", {x0 + w - .2f, 1.05f, -hz - .06f}, {0, 0, -1});
    b.socket("hinge", {-W * .5f, H * .5f, 0}, {0, 1, 0});
    b.socket("opening", {0, H * .5f, 0});
}

/// Ionic column from y0 to y1 at (x, z): base mouldings, fluted shaft, volute capital.
void ionicColumn(Builder& b, float x, float z, float y0, float y1, float r, unsigned salt) {
    Builder::LatheOpts caps; caps.capStart = caps.capEnd = true;
    const float hb = .12f, hc = .14f;
    b.box(M::Marble, {x, y0 + .03f, z}, {r * 1.45f, .03f, r * 1.45f}, salt);
    b.lathe(M::Marble, at({x, y0 + .06f, z}), b.mid() ? std::vector<Vec2>{{r * 1.35f, 0}, {r * 1.38f, .02f}, {r * 1.3f, .035f}, {r * 1.1f, .045f},
                                                                         {r * 1.22f, .06f}, {r * 1.18f, .075f}, {r * 1.05f, .09f}}
                                                    : std::vector<Vec2>{{r * 1.3f, 0}, {r * 1.1f, .09f}}, b.rs(), salt, caps);
    const float s0 = y0 + hb, s1 = y1 - hc;
    b.turned(M::Marble, {x, s0, z}, {x, s1, z}, {{0, r}, {.3f, r * .98f}, {.7f, r * .92f}, {1, r * .86f}}, b.rs(), salt);
    if (b.fine()) {
        const int flutes = 12;
        for (int k = 0; k < flutes; ++k) {
            const float a = kTwoPi * (k + .5f) / flutes;
            const Vec3 d{dm::cos(a), 0, dm::sin(a)};
            b.beam(M::Marble, Vec3{x, s0 + .03f, z} + d * (r * .99f), Vec3{x, s1 - .03f, z} + d * (r * .86f), .006f, .006f, salt, d);
        }
    }
    b.lathe(M::Marble, at({x, s1, z}), {{r * .86f, 0}, {r * .95f, .01f}, {r * 1.15f, .05f}, {r * 1.1f, .07f}}, b.rs(), salt, caps);
    b.box(M::Marble, {x, s1 + .085f, z}, {r * 1.3f, .015f, r * 1.25f}, salt);
    b.box(M::Marble, {x, y1 - .02f, z}, {r * 1.4f, .02f, r * 1.4f}, salt);
    if (b.mid()) for (float s : {-1.f, 1.f}) {
        if (b.fine()) {
            for (float dz : {-r * .9f, r * .9f}) {
                auto vol = Builder::spiral({x + s * r * 1.05f, s1 + .045f, z + dz}, {0, 1, 0}, {s, 0, 0}, .05f, .01f, kPi * .3f, kPi * 3.4f, 18);
                b.tube(M::Marble, vol, {.012f}, 5, salt);
            }
        } else {
            b.cyl(M::Marble, {x + s * r * 1.05f, s1 + .045f, z - r * .9f}, {x + s * r * 1.05f, s1 + .045f, z + r * .9f}, .045f, .045f, 6, salt);
        }
    }
}

void templeDoor(Builder& b) {
    const float W = b.v(1.4f, .05f), H = b.v(2.7f, .04f), cr = .13f, jd = .4f, lt = .07f;
    b.parts[0].name = "frame";
    const float cx = W * .5f + .1f + cr * 1.45f;
    for (float s : {-1.f, 1.f}) {
        // Door jamb, then a free-standing Ionic column in front.
        b.box(M::Marble, {s * (W * .5f + .05f), H * .5f, 0}, {.05f, H * .5f, jd * .5f}, 1);
        b.collider({s * (W * .5f + .05f), H * .5f, 0}, {.05f, H * .5f, jd * .5f});
        ionicColumn(b, s * cx, jd * .5f + .02f, 0, H + .1f, cr, 2);
        b.collider({s * cx, (H + .1f) * .5f, jd * .5f + .02f}, {cr * 1.45f, (H + .1f) * .5f, cr * 1.45f});
        if (b.mid()) b.box(M::Marble, {s * (cx + cr * 1.2f), (H + .1f) * .5f, 0}, {cr * 1.2f, (H + .1f) * .5f, jd * .5f}, 3);
    }
    // Entablature: architrave in three fasciae, frieze with rosettes, dentil cornice.
    const float ew = cx + cr * 2.4f, ey = H + .1f;
    b.box(M::Marble, {0, ey + .07f, .05f}, {ew, .07f, jd * .5f + .12f}, 4);
    b.collider({0, ey + .2f, .05f}, {ew, .2f, jd * .5f + .12f});
    if (b.mid()) for (int k = 1; k < 3; ++k) b.box(M::Marble, {0, ey + .02f * k + .035f, jd * .5f + .17f + .008f * k}, {ew - .02f, .02f, .008f}, 5);
    b.box(M::Marble, {0, ey + .22f, .04f}, {ew - .02f, .08f, jd * .5f + .1f}, 6);
    if (b.fine()) for (int k = 0; k < 7; ++k) b.stud(M::Gold, {-ew + .2f + k * (2.f * ew - .4f) / 6.f, ey + .22f, jd * .5f + .14f}, {0, 0, 1}, .03f, 7);
    b.box(M::Marble, {0, ey + .33f, .07f}, {ew + .06f, .03f, jd * .5f + .16f}, 8);
    if (b.fine()) for (int k = 0; k < 28; ++k) b.box(M::Marble, {-ew + .04f + k * (2.f * ew - .08f) / 27.f, ey + .29f, jd * .5f + .2f}, {.015f, .015f, .015f}, 9);
    // Pediment with raking cornice and acroteria.
    const float py = ey + .36f, ph = .45f;
    b.prism(M::Marble, at({0, py, .06f}), {{-ew, 0}, {ew, 0}, {0, ph}}, jd * .5f + .1f, 10);
    if (b.mid()) {
        for (float s : {-1.f, 1.f})
            b.beam(M::Marble, {s * ew, py + .02f, jd * .5f + .18f}, {0, py + ph + .02f, jd * .5f + .18f}, .035f, .03f, 11, {0, 0, 1});
        b.dye = {.62f, .3f, .2f};
        b.prism(M::Marble, at({0, py + .04f, jd * .5f + .162f}), {{-ew + .25f, 0}, {ew - .25f, 0}, {0, ph - .14f}}, .002f, 12);
        b.dye = {1, 1, 1};
    }
    if (b.fine()) {
        for (float x : {-ew, ew}) b.prism(M::Gold, at({x, py, jd * .5f + .14f}), {{-.06f, 0}, {.06f, 0}, {.04f, .08f}, {0, .13f}, {-.04f, .08f}}, .012f, 13);
        b.prism(M::Gold, at({0, py + ph, jd * .5f + .14f}), {{-.08f, 0}, {.08f, 0}, {.05f, .1f}, {0, .17f}, {-.05f, .1f}}, .012f, 13);
        b.stud(M::Gold, {0, py + ph * .35f, jd * .5f + .17f}, {0, 0, 1}, .06f, 14);
    }
    // Threshold step.
    b.box(M::Marble, {0, .02f, .1f}, {ew, .02f, jd * .5f + .3f}, 15);

    b.part("leaf", PropJoint::Hinge, {-W * .5f + .002f, 0, 0}, {0, 1, 0}, 0.f, 1.6f);
    const float x0 = -W * .5f + .002f, w = W - .006f, hz = lt * .5f, ly = .045f, lh = H - .05f;
    b.box(M::Bronze, {x0 + w * .5f, ly + lh * .5f, 0}, {w * .5f, lh * .5f, hz}, 20);
    b.collider({x0 + w * .5f, ly + lh * .5f, 0}, {w * .5f, lh * .5f, hz + .03f});
    cardo(b, x0 - .002f, H, .016f);
    if (b.mid()) {
        // Coffered panels (4 x 2) with lion bosses and gilt rosettes, both faces.
        const int rows = 4, cols = 2;
        for (float s : {-1.f, 1.f}) {
            for (int r = 0; r <= rows; ++r) b.box(M::Bronze, {x0 + w * .5f, ly + .05f + r * (lh - .1f) / rows, s * (hz + .008f)}, {w * .5f - .03f, .03f, .008f}, 21);
            for (int c = 0; c <= cols; ++c) b.box(M::Bronze, {x0 + .05f + c * (w - .1f) / cols, ly + lh * .5f, s * (hz + .008f)}, {.03f, lh * .5f - .03f, .008f}, 21);
            if (b.fine()) for (int r = 0; r < rows; ++r) for (int c = 0; c < cols; ++c) {
                const Vec3 cc{x0 + .05f + (c + .5f) * (w - .1f) / cols, ly + .05f + (r + .5f) * (lh - .1f) / rows, s * (hz + .002f)};
                b.box(M::Bronze, cc, {(w - .1f) / cols * .5f - .08f, (lh - .1f) / rows * .5f - .08f, .006f}, 22);
                b.stud(M::Gold, cc + Vec3{0, 0, s * .006f}, {0, 0, s}, .035f, 23);
                for (int k = 0; k < 8; ++k) {
                    const float a = kTwoPi * k / 8.f;
                    b.stud(M::Gold, cc + Vec3{.06f * dm::cos(a), .06f * dm::sin(a), s * .006f}, {0, 0, s}, .01f, 23);
                }
            }
            const Vec3 kn{x0 + w - .25f, 1.2f, s * (hz + .016f)};
            b.cyl(M::Bronze, kn, kn + Vec3{0, 0, s * .012f}, .07f, .06f, b.rs(2), 24);
            b.torus(M::Bronze, rotX(kn + Vec3{0, -.07f, s * .02f}, kPi * .5f), .07f, .009f, b.rs(), 5, 24);
        }
    }
    b.socket("handle_front", {x0 + w - .25f, 1.15f, hz + .08f});
    b.socket("handle_back", {x0 + w - .25f, 1.15f, -hz - .08f}, {0, 0, -1});
    b.socket("hinge", {-W * .5f, H * .5f, 0}, {0, 1, 0});
    b.socket("opening", {0, H * .5f, 0});
}

void hatch(Builder& b) {
    const float W = b.v(.9f, .08f), D = b.v(.8f, .08f), fh = .06f, fw = .12f;
    b.parts[0].name = "frame";
    for (float s : {-1.f, 1.f}) {
        b.box(M::Stone, {s * (W * .5f + fw * .5f), fh * .5f, 0}, {fw * .5f, fh * .5f, D * .5f + fw}, 1 + (s > 0));
        b.box(M::Stone, {0, fh * .5f, s * (D * .5f + fw * .5f)}, {W * .5f, fh * .5f, fw * .5f}, 3 + (s > 0));
        b.collider({s * (W * .5f + fw * .5f), fh * .5f, 0}, {fw * .5f, fh * .5f, D * .5f + fw});
    }
    if (b.fine()) {
        // Worn marble edging slabs with joints and bronze clamps.
        for (int k = 0; k < 4; ++k) {
            b.dye = {.95f, .95f, .93f};
            b.box(M::Marble, {-W * .5f - fw + .15f + k * (W + 2.f * fw - .3f) / 3.f, fh + .005f, D * .5f + fw * .5f}, {.1f, .005f, fw * .5f - .01f}, 5);
            b.dye = {1, 1, 1};
            b.box(M::Bronze, {-W * .5f - fw * .5f, fh + .004f, -D * .5f + k * D / 3.f}, {.012f, .004f, .03f}, 6);
        }
    }
    b.part("lid", PropJoint::Hinge, {0, fh, -D * .5f}, {-1, 0, 0}, 0.f, 1.9f);
    const int planks = b.mid() ? 5 : 1;
    for (int i = 0; i < planks; ++i) {
        const float pw = W / planks;
        b.box(M::Wood, {-W * .5f + pw * (i + .5f), fh + .02f, 0}, {pw * .5f - (b.fine() ? .002f : 0.f), .02f, D * .5f - .002f}, 10 + i);
    }
    b.collider({0, fh + .02f, 0}, {W * .5f, .03f, D * .5f});
    if (b.mid()) {
        for (float x : {-W * .3f, W * .3f}) {
            b.box(M::Bronze, {x, fh + .043f, 0}, {.03f, .003f, D * .5f - .01f}, 20);
            if (b.fine()) for (int k = 0; k < 5; ++k) b.stud(M::Bronze, {x, fh + .046f, -D * .5f + .06f + k * (D - .12f) / 4.f}, {0, 1, 0}, .008f, 20);
            b.cyl(M::Bronze, {x - .04f, fh + .02f, -D * .5f - .005f}, {x + .04f, fh + .02f, -D * .5f - .005f}, .014f, .014f, 8, 21);
        }
        b.stud(M::Bronze, {0, fh + .04f, D * .3f}, {0, 1, 0}, .025f, 22);
        b.torus(M::Bronze, at({0, fh + .05f, D * .3f + .04f}), .04f, .007f, b.rs(), 5, 23);
    }
    b.socket("handle", {0, fh + .1f, D * .3f + .04f}, {0, 1, 0});
    b.socket("opening", {0, 0, 0}, {0, -1, 0});
}

void latticeGate(Builder& b) {
    const float W = b.v(1.3f, .06f), H = b.v(1.6f, .05f), pw = .3f;
    b.parts[0].name = "frame";
    for (float s : {-1.f, 1.f}) {
        const float x = s * (W * .5f + pw * .5f);
        b.ashlar({x, (H + .2f) * .5f, 0}, {pw * .5f, (H + .2f) * .5f, pw * .5f}, .25f, pw, 1 + (s > 0) * 300);
        b.collider({x, (H + .2f) * .5f, 0}, {pw * .5f, (H + .2f) * .5f, pw * .5f});
        b.box(M::Marble, {x, H + .23f, 0}, {pw * .5f + .03f, .03f, pw * .5f + .03f}, 2);
        // Pine-cone finial on a small plinth.
        if (b.mid()) {
            b.box(M::Marble, {x, H + .3f, 0}, {.08f, .04f, .08f}, 3);
            b.turned(M::Bronze, {x, H + .34f, 0}, {x, H + .58f, 0}, b.fine()
                ? std::vector<Vec2>{{0, .03f}, {.15f, .07f}, {.4f, .085f}, {.7f, .06f}, {.9f, .03f}, {1, .005f}} : std::vector<Vec2>{{0, .07f}, {1, .01f}}, b.rs(), 4);
            if (b.fine()) for (int r = 0; r < 4; ++r) for (int k = 0; k < 8; ++k) {
                const float a = kTwoPi * (k + .5f * r) / 8.f, y = H + .38f + r * .045f, rr = r < 2 ? .07f + .01f * r : .085f - .015f * (r - 1);
                b.stud(M::Bronze, {x + rr * dm::cos(a), y, rr * dm::sin(a)}, {dm::cos(a), .3f, dm::sin(a)}, .014f, 5);
            }
        }
    }
    b.box(M::Stone, {0, .01f, 0}, {W * .5f, .01f, pw * .4f}, 6);

    b.part("leaf", PropJoint::Hinge, {-W * .5f + .002f, 0, 0}, {0, 1, 0}, 0.f, 1.5f);
    const float x0 = -W * .5f + .002f, w = W - .006f, y0 = .06f, y1 = H, bt = .02f;
    // Frame bars.
    for (float x : {x0 + bt, x0 + w - bt}) b.box(M::Bronze, {x, (y0 + y1) * .5f, 0}, {bt, (y1 - y0) * .5f, bt}, 10);
    for (float y : {y0, y1 - bt, (y0 + y1) * .5f}) b.box(M::Bronze, {x0 + w * .5f, y, 0}, {w * .5f, bt, bt}, 11);
    // Cancelli: diagonal lattice in the two fields.
    const int n = b.fine() ? 5 : b.mid() ? 3 : 1;
    for (int half = 0; half < 2; ++half) {
        const float fy0 = half ? (y0 + y1) * .5f : y0, fy1 = half ? y1 - bt : (y0 + y1) * .5f, fh = fy1 - fy0;
        for (int i = -n; i <= n; ++i) for (float d : {-1.f, 1.f}) {
            // Lines x = c + d*(y - fy0) clipped to the field.
            const float c = x0 + w * .5f + i * w / (2.f * n + 1.f) - d * fh * .5f;
            float ya = fy0, yb = fy1;
            float xa = c + d * (ya - fy0), xb = c + d * (yb - fy0);
            const float lo = x0 + bt, hi = x0 + w - bt;
            if (xa < lo) { ya += (lo - xa) / d; xa = lo; } if (xa > hi) { ya += (hi - xa) / d; xa = hi; }
            if (xb < lo) { yb += (lo - xb) / d; xb = lo; } if (xb > hi) { yb += (hi - xb) / d; xb = hi; }
            if (yb - ya < .05f || ya < fy0 - 1e-3f || yb > fy1 + 1e-3f) continue;
            b.beam(M::Bronze, {xa, ya, 0}, {xb, yb, 0}, .008f, .008f, 12, {0, 0, 1});
        }
    }
    // Central medallion with a gorgon face suggestion.
    const Vec3 mc{x0 + w * .5f, (y0 + y1) * .5f, 0};
    b.cyl(M::Bronze, mc - Vec3{0, 0, .02f}, mc + Vec3{0, 0, .02f}, .13f, .13f, b.rs(), 13);
    if (b.fine()) for (float s : {-1.f, 1.f}) {
        b.torus(M::Gold, rotX(mc + Vec3{0, 0, s * .02f}, kPi * .5f), .12f, .008f, b.rs() * 2, 4, 14);
        b.stud(M::Gold, mc + Vec3{0, 0, s * .02f}, {0, 0, s}, .06f, 14);
        for (int k = 0; k < 12; ++k) {
            const float a = kTwoPi * k / 12.f;
            b.stud(M::Bronze, mc + Vec3{.09f * dm::cos(a), .09f * dm::sin(a), s * .02f}, {0, 0, s}, .01f, 15);
        }
    }
    b.cyl(M::Bronze, {x0 + .01f, y0 - .03f, 0}, {x0 + .01f, y1, 0}, .01f, .01f, 6, 16);
    b.collider({x0 + w * .5f, (y0 + y1) * .5f, 0}, {w * .5f, (y1 - y0) * .5f, .03f});
    b.socket("handle_front", {x0 + w - .1f, 1.f, .06f});
    b.socket("hinge", {-W * .5f, H * .5f, 0}, {0, 1, 0});
    b.socket("opening", {0, (y0 + y1) * .5f, 0});
}

// ---------------------------------------------------------------- tools (lying along +X)
/// Wooden handle lying on the ground along x from x0 to x1 (resting on y = 0).
/// `cy` > r: the haft is held off the ground by a larger fitting (no resting facet then).
void handle(Builder& b, float x0, float x1, float r, unsigned salt, float cy = 0) {
    const float y = cy > 0 ? cy : r;
    if (b.fine()) b.turned(M::Wood, {x0, y, 0}, {x1, y, 0}, {{0, r * .9f}, {.03f, r}, {.5f, r * .92f}, {.97f, r}, {1, r * .95f}}, b.rs(2), salt);
    else b.cyl(M::Wood, {x0, y, 0}, {x1, y, 0}, r, r, b.rs(2), salt);
    if (cy <= 0) b.box(M::Wood, {(x0 + x1) * .5f, .0015f, 0}, {(x1 - x0) * .3f, .0015f, r * .5f}, salt); // flat resting facet
}

void sickle(Builder& b) {
    const float Lh = b.v(.14f, .08f), R = b.v(.17f, .08f), r = .016f, cy = r * 1.05f + .004f;
    handle(b, -Lh, 0, r, 1, cy);
    if (b.mid()) {
        b.torus(M::Bronze, rotZ({.004f, cy, 0}, kPi * .5f), r * 1.05f, .004f, b.rs(2), 4, 2);
        if (b.fine()) b.cyl(M::Bronze, {-Lh, cy, 0}, {-Lh - .012f, cy, 0}, r * .9f, r * .7f, b.rs(2), 2);
    }
    // Crescent blade lying flat, made of convex quads between an outer and inner arc.
    Frame ff; ff.o = {0, cy - .003f, 0}; ff.x = {1, 0, 0}; ff.y = {0, 0, -1}; ff.z = {0, 1, 0};
    const int n = b.fine() ? 16 : b.mid() ? 8 : 4;
    const Vec2 c{R * .9f, -R * .05f};
    auto outer = [&](float t) { const float a = kPi * (1.05f - .95f * t); return Vec2{c.x + R * dm::cos(a), c.y + R * dm::sin(a)}; };
    auto inner = [&](float t) {
        const float a = kPi * (1.05f - .95f * t), rr = R * (.72f + .26f * t);
        return Vec2{c.x + rr * dm::cos(a) + R * .12f * (1.f - t), c.y + rr * dm::sin(a) * .85f};
    };
    for (int i = 0; i < n; ++i) {
        const float t0 = static_cast<float>(i) / n, t1 = static_cast<float>(i + 1) / n;
        Poly q{inner(t0), outer(t0), outer(t1), inner(t1)};
        // Ensure counter-clockwise order.
        float area = 0;
        for (std::size_t k = 0; k < q.size(); ++k) area += q[k].x * q[(k + 1) % 4].y - q[(k + 1) % 4].x * q[k].y;
        if (area < 0) std::reverse(q.begin(), q.end());
        b.prism(M::Iron, ff, q, .003f, 3);
        if (b.fine()) {
            // Bright honed cutting edge along the inner arc.
            b.dye = {1.9f, 1.9f, 1.95f};
            const Vec2 a = inner(t0), bb = inner(t1);
            const Vec2 ma = lerp(a, outer(t0), .12f), mb = lerp(bb, outer(t1), .12f);
            Poly e{a, ma, mb, bb};
            area = 0;
            for (std::size_t k = 0; k < 4; ++k) area += e[k].x * e[(k + 1) % 4].y - e[(k + 1) % 4].x * e[k].y;
            if (area < 0) std::reverse(e.begin(), e.end());
            b.prism(M::Iron, Frame{{0, cy - .0025f, 0}, ff.x, ff.y, ff.z}, e, .003f, 4);
            b.dye = {1, 1, 1};
        }
    }
    // Tang into the handle.
    b.box(M::Iron, {.0f, cy - .003f, 0}, {.02f, .003f, .006f}, 5);
    b.socket("grip", {-Lh * .5f, cy, 0}, {1, 0, 0});
    b.socket("edge", {R * .9f, cy, -R * .5f});
}

void dolabra(Builder& b) {
    const float Lh = b.v(.75f, .08f), hw = b.v(.16f, .1f), r = .018f, hy = .022f;
    handle(b, -Lh * .5f, Lh * .5f, r, 1, hy);
    const float x = Lh * .5f - .04f;
    // Socketed iron head: axe blade on +z, pick on -z, lying flat.
    b.box(M::Iron, {x, hy, 0}, {.028f, hy, .045f}, 2);
    Frame ff; ff.o = {x, hy, 0}; ff.x = {1, 0, 0}; ff.y = {0, 0, -1}; ff.z = {0, 1, 0};
    b.prism(M::Iron, ff, {{-.02f, -.04f}, {-.035f, -hw}, {.045f, -hw}, {.02f, -.04f}}, b.mid() ? .012f : .015f, 3);
    if (b.fine()) {
        b.dye = {1.8f, 1.8f, 1.85f};
        b.prism(M::Iron, Frame{{x, hy, 0}, ff.x, ff.y, ff.z}, {{.044f, -hw + .012f}, {-.034f, -hw + .012f}, {-.035f, -hw}, {.045f, -hw}}, .006f, 4);
        b.dye = {1, 1, 1};
    }
    std::vector<Vec3> pick;
    for (int i = 0; i <= (b.fine() ? 8 : 2); ++i) {
        const float t = i / (b.fine() ? 8.f : 2.f);
        pick.push_back({x - .03f * t * t, hy, -.04f - hw * .85f * t});
    }
    std::vector<float> rad;
    for (std::size_t i = 0; i < pick.size(); ++i) rad.push_back(.016f * (1.f - .9f * static_cast<float>(i) / (pick.size() - 1)));
    b.tube(M::Iron, pick, rad, b.mid() ? 6 : 4, 5);
    if (b.fine()) {
        // Bronze edge guard (as found on legionary dolabrae) and wedge.
        b.box(M::Bronze, {x + .005f, hy, hw + .008f}, {.045f, .014f, .008f}, 6);
        for (float dx : {-.02f, .02f}) b.stud(M::Bronze, {x + dx, hy * 2.f, hw - .01f}, {0, 1, 0}, .006f, 6);
        b.box(M::Wood, {x, hy * 2.f + .001f, 0}, {.012f, .002f, .02f}, 7);
        for (int k = 0; k < 4; ++k) b.torus(M::Leather, rotZ({-Lh * .42f + k * .02f, hy, 0}, kPi * .5f), r * 1.02f, .003f, 10, 4, 8);
    }
    b.socket("grip", {-Lh * .35f, hy, 0}, {1, 0, 0});
    b.socket("strike", {x, hy, hw});
}

void hoe(Builder& b) {
    const float Lh = b.v(1.1f, .08f), bw = b.v(.2f, .1f), r = .018f, cy = r * 1.4f;
    handle(b, -Lh * .5f, Lh * .5f, r, 1, cy);
    const float x = Lh * .5f;
    // Eye ring around the haft end, then a wide trapezoid blade lying flat.
    b.turned(M::Iron, {x - .05f, cy, 0}, {x + .01f, cy, 0}, {{0, r * 1.25f}, {.5f, r * 1.4f}, {1, r * 1.25f}}, b.rs(2), 2);
    Frame ff; ff.o = {x, .004f, 0}; ff.x = {1, 0, 0}; ff.y = {0, 0, -1}; ff.z = {0, 1, 0};
    b.prism(M::Iron, ff, {{-.02f, -bw * .3f}, {.18f, -bw * .5f}, {.2f, -bw * .45f}, {.2f, bw * .45f}, {.18f, bw * .5f}, {-.02f, bw * .3f}}, .004f, 3);
    if (b.fine()) {
        b.dye = {1.7f, 1.7f, 1.75f};
        b.box(M::Iron, {x + .197f, .0045f, 0}, {.006f, .0045f, bw * .44f}, 4);
        b.dye = {1, 1, 1};
        b.beam(M::Iron, {x - .02f, .011f, 0}, {x + .12f, .011f, 0}, .006f, .003f, 5, {0, 0, 1}); // spine rib
        b.box(M::Wood, {x + .015f, cy + r + .001f, 0}, {.01f, .002f, .01f}, 6);
    }
    b.socket("grip", {-Lh * .3f, cy, 0}, {1, 0, 0});
    b.socket("blade", {x + .2f, .004f, 0});
}

void trident(Builder& b) {
    const float Lh = b.v(1.6f, .06f), Lp = b.v(.3f, .1f), r = .016f, sp = .07f, cy = r * 1.35f;
    handle(b, -Lh * .5f, Lh * .5f, r, 1, cy);
    const float x = Lh * .5f;
    b.turned(M::Bronze, {x - .08f, cy, 0}, {x + .02f, cy, 0}, b.fine()
        ? std::vector<Vec2>{{0, r * 1.05f}, {.2f, r * 1.3f}, {.3f, r * 1.1f}, {.7f, r * 1.15f}, {.8f, r * 1.35f}, {1, r * 1.2f}}
        : std::vector<Vec2>{{0, r * 1.2f}, {1, r * 1.2f}}, b.rs(2), 2);
    // Crossbar lying flat, three tines with barbs.
    b.cyl(M::Iron, {x + .03f, cy, -sp - .01f}, {x + .03f, cy, sp + .01f}, .011f, .011f, 6, 3);
    for (int k = -1; k <= 1; ++k) {
        const float z = k * sp;
        std::vector<Vec3> tine;
        const int n = b.fine() ? 6 : 1;
        for (int i = 0; i <= n; ++i) {
            const float t = static_cast<float>(i) / n;
            tine.push_back({x + .03f + (k == 0 ? Lp * 1.1f : Lp) * t, cy, z * (1.f + .15f * dm::sin(kPi * t))});
        }
        b.tube(M::Iron, tine, {.008f, .006f}, b.mid() ? 6 : 4, 4);
        b.cyl(M::Iron, tine.back(), tine.back() + Vec3{.035f, 0, 0}, .009f, .0005f, b.mid() ? 6 : 4, 4);
        if (b.fine()) {
            Frame ff; ff.o = tine.back() + Vec3{.02f, 0, 0}; ff.x = {1, 0, 0}; ff.y = {0, 0, -1}; ff.z = {0, 1, 0};
            b.prism(M::Iron, ff, {{-.03f, 0}, {.008f, -.004f}, {-.02f, -.02f}}, .003f, 5);
            b.prism(M::Iron, ff, {{-.03f, 0}, {-.02f, .02f}, {.008f, .004f}}, .003f, 5);
        }
    }
    if (b.fine()) {
        b.dye = {.7f, .2f, .15f};
        for (int k = 0; k < 6; ++k) b.torus(M::Rope, rotZ({x - .1f - k * .012f, cy, 0}, kPi * .5f), r * 1.05f, .003f, 10, 4, 6);
        b.dye = {1, 1, 1};
    }
    b.box(M::Iron, {x + .03f, cy - .009f, 0}, {.01f, .002f, sp}, 7);
    b.socket("grip", {-Lh * .2f, cy, 0}, {1, 0, 0});
    b.socket("tip", {x + .03f + Lp * 1.1f + .035f, cy, 0});
}

void quern(Builder& b) {
    const float R = b.v(.24f, .08f), H1 = b.v(.12f, .1f), H2 = b.v(.14f, .1f);
    // Board with a rim catching the flour, lower stone (meta), upper stone (catillus).
    b.box(M::Wood, {0, .02f, 0}, {R + .14f, .02f, R + .14f}, 1);
    if (b.mid()) for (float s : {-1.f, 1.f}) {
        b.box(M::Wood, {s * (R + .125f), .06f, 0}, {.015f, .025f, R + .14f}, 2);
        b.box(M::Wood, {0, .06f, s * (R + .125f)}, {R + .11f, .025f, .015f}, 2);
    }
    if (b.fine()) {
        b.dye = {1.15f, 1.12f, 1.05f};
        Builder::LatheOpts heap; heap.capStart = true; heap.wobble = .1f;
        b.lathe(M::Cloth, at({0, .04f, 0}), {{R + .06f, 0}, {R + .04f, .008f}, {R + .01f, .014f}}, b.rs(), 3, heap); // spilled flour ring
        b.dye = {1, 1, 1};
    }
    Builder::LatheOpts st; st.capStart = st.capEnd = true; st.wobble = b.fine() ? .015f : 0.f;
    b.lathe(M::Stone, at({0, .04f, 0}), {{R * .98f, 0}, {R, H1 * .6f}, {R * .9f, H1}, {R * .3f, H1 + .03f}}, b.rs(), 4, st);
    const float y2 = .04f + H1 + .005f;
    Builder::LatheOpts up; up.capStart = true; up.wobble = b.fine() ? .02f : 0.f;
    b.lathe(M::Stone, at({0, y2, 0}), b.mid()
        ? std::vector<Vec2>{{R * .95f, 0}, {R * 1.01f, .02f}, {R * .98f, H2}, {R * .9f, H2 + .01f}, {R * .25f, H2 - .03f}, {R * .12f, H2 - .06f}, {R * .12f, H2 - .1f}, {0, H2 - .1f}}
        : std::vector<Vec2>{{R, 0}, {R, H2}, {R * .2f, H2 - .04f}, {0, H2 - .04f}}, b.rs(), 5, up);
    if (b.mid()) {
        // Iron rynd across the eye and a grain heap in the hopper.
        b.box(M::Iron, {0, y2 + H2 - .08f, 0}, {R * .16f, .008f, .012f}, 6);
        b.dye = {.95f, .82f, .6f};
        Builder::LatheOpts g; g.capStart = true; g.wobble = .15f;
        b.lathe(M::Straw, at({0, y2 + H2 - .06f, 0}), {{R * .45f, 0}, {R * .3f, .02f}, {R * .05f, .03f}}, b.rs(), 7, g);
        b.dye = {1, 1, 1};
    }
    // Wooden handle peg set in the rim.
    b.turned(M::Wood, {R * .75f, y2 + H2 - .01f, 0}, {R * .75f, y2 + H2 + .17f, 0}, b.fine()
        ? std::vector<Vec2>{{0, .016f}, {.1f, .018f}, {.9f, .015f}, {1, .012f}} : std::vector<Vec2>{{0, .016f}, {1, .014f}}, b.rs(2), 8);
    if (b.fine()) {
        b.box(M::Iron, {R * .75f, y2 + H2 + .005f, 0}, {.03f, .006f, .03f}, 9);
        // Grain sack beside it.
        Builder::LatheOpts sack; sack.capStart = sack.capEnd = true; sack.wobble = .08f; sack.folds = .03f;
        b.lathe(M::Cloth, at({-R - .02f, .04f, R * .6f}), {{.06f, 0}, {.09f, .04f}, {.085f, .13f}, {.05f, .18f}, {.02f, .2f}}, b.rs(), 10, sack);
    }
    b.cylindrical = true;
    b.socket("handle", {R * .75f, y2 + H2 + .1f, 0}, {0, 1, 0});
    b.socket("hopper", {0, y2 + H2, 0}, {0, 1, 0});
}

// ---------------------------------------------------------------- containers
/// Open vessel: outer profile (radius, height) bottom to top, then a lip and the inside down to `floor`.
std::vector<Vec2> vessel(const std::vector<Vec2>& outer, float wall, float depth) {
    std::vector<Vec2> path = outer;
    const Vec2 top = outer.back();
    path.push_back({top.x - wall, top.y});
    path.push_back({top.x - wall * 1.2f, top.y - depth});
    path.push_back({0, top.y - depth});
    return path;
}
/// Dark painted band over a vessel between heights y0 and y1 (radius from `profile`).
void band(Builder& b, M m, Vec3 base, const std::vector<Vec2>& profile, float y0, float y1, Vec3 color, unsigned salt) {
    std::vector<Vec2> part;
    auto radiusAt = [&](float y) {
        for (std::size_t i = 1; i < profile.size(); ++i)
            if (y <= profile[i].y && y >= profile[i - 1].y) {
                const float t = (y - profile[i - 1].y) / std::max(1e-5f, profile[i].y - profile[i - 1].y);
                return profile[i - 1].x + (profile[i].x - profile[i - 1].x) * t;
            }
        return profile.back().x;
    };
    part.push_back({radiusAt(y0), y0});
    for (const auto& p : profile) if (p.y > y0 && p.y < y1) part.push_back(p);
    part.push_back({radiusAt(y1), y1});
    b.dye = color;
    Builder::LatheOpts o; o.scale = 1.004f;
    b.lathe(m, at(base), part, b.rs(), salt, o);
    b.dye = {1, 1, 1};
}

void amphora(Builder& b) {
    const float H = b.v(.78f, .08f), R = b.v(.17f, .1f), y0 = .07f;
    const std::vector<Vec2> prof = b.detail == 2
        ? std::vector<Vec2>{{.02f, 0}, {R * .7f, H * .25f}, {R, H * .55f}, {.05f, H * .82f}, {.06f, H}}
        : std::vector<Vec2>{{0, 0}, {.022f, 0}, {.028f, .03f}, {.02f, .06f}, {R * .3f, H * .14f}, {R * .68f, H * .28f}, {R * .93f, H * .45f},
                            {R, H * .56f}, {R * .93f, H * .65f}, {R * .6f, H * .74f}, {.055f, H * .8f}, {.05f, H * .93f}, {.058f, H * .96f}, {.062f, H}};
    Builder::LatheOpts o; o.capStart = true;
    b.lathe(M::Terracotta, at({0, y0, 0}), vessel(prof, .012f, .08f), b.rs(), 1, o);
    if (b.mid()) {
        // Two strap handles from neck to shoulder.
        for (float s : {-1.f, 1.f}) {
            std::vector<Vec3> h;
            const int n = b.fine() ? 8 : 3;
            for (int i = 0; i <= n; ++i) {
                const float t = static_cast<float>(i) / n;
                h.push_back({s * (.05f + .07f * dm::sin(kPi * .8f * t) + (R * .55f - .05f) * t * t), y0 + H * (.92f - .2f * t) + .04f * dm::sin(kPi * t), 0});
            }
            b.tube(M::Terracotta, h, {.013f}, b.rs(3), 2);
        }
    }
    if (b.fine()) {
        band(b, M::Terracotta, {0, y0, 0}, prof, H * .5f, H * .53f, kBlackGlaze, 3);
        band(b, M::Terracotta, {0, y0, 0}, prof, H * .6f, H * .62f, kBlackGlaze, 3);
        // Pitch stopper and a painted dipinto label.
        b.dye = {.12f, .1f, .09f};
        b.cyl(M::Terracotta, {0, y0 + H - .03f, 0}, {0, y0 + H - .01f, 0}, .047f, .047f, b.rs(2), 4);
        b.dye = {.9f, .9f, .85f};
        for (int k = 0; k < 4; ++k) b.box(M::Terracotta, {-.03f + k * .02f, y0 + H * .68f, R * .73f}, {.006f, .012f, .002f}, 5);
        b.dye = {1, 1, 1};
    }
    // Iron ring stand with three legs.
    const float ry = .3f, rr = R * .76f;
    b.torus(M::Iron, at({0, ry, 0}), rr, .008f, b.rs(), 4, 6);
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        b.beam(M::Iron, d * rr + Vec3{0, ry, 0}, d * (rr + .1f) + Vec3{0, .012f, 0}, .008f, .008f, 7, {0, 1, 0});
        b.box(M::Iron, d * (rr + .1f) + Vec3{0, .006f, 0}, {.016f, .006f, .016f}, 8);
    }
    if (b.mid()) b.torus(M::Iron, at({0, .08f, 0}), rr + .075f, .006f, b.rs(), 4, 9);
    b.cylindrical = true;
    b.socket("mouth", {0, y0 + H, 0}, {0, 1, 0});
    b.socket("grip", {.12f, y0 + H * .85f, 0}, {1, 0, 0});
}

/// Twisted-rope relief band (pithos decoration); LOD >= 1: a plain torus.
void ropeBand(Builder& b, M m, float y, float R, float r, unsigned salt) {
    if (!b.fine()) { b.torus(m, at({0, y, 0}), R, r, b.rs(), 4, salt); return; }
    const int n = 120;
    std::vector<Vec3> pts;
    for (int i = 0; i <= n; ++i) {
        const float a = kTwoPi * i / n, tw = a * 24.f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        pts.push_back(d * (R + r * .6f * dm::cos(tw)) + Vec3{0, y + r * .6f * dm::sin(tw), 0});
    }
    b.tube(m, pts, {r * .75f}, 5, salt, false);
}

void pithos(Builder& b) {
    const float H = b.v(1.15f, .08f), R = b.v(.42f, .08f);
    const std::vector<Vec2> prof = b.mid()
        ? std::vector<Vec2>{{0, 0}, {R * .42f, 0}, {R * .5f, H * .05f}, {R * .78f, H * .22f}, {R * .96f, H * .45f}, {R, H * .6f}, {R * .93f, H * .76f},
                            {R * .7f, H * .88f}, {R * .56f, H * .93f}, {R * .6f, H * .96f}, {R * .62f, H}}
        : std::vector<Vec2>{{0, 0}, {R * .45f, 0}, {R, H * .6f}, {R * .6f, H}};
    Builder::LatheOpts o; o.capStart = true; o.wobble = b.fine() ? .008f : 0.f;
    b.lathe(M::Terracotta, at({}), vessel(prof, .04f, .12f), b.rs(), 1, o);
    if (b.mid()) for (float t : {.36f, .58f, .8f}) {
        const float y = H * t, rr = t < .5f ? R * .9f : t < .7f ? R * .985f : R * .84f;
        ropeBand(b, M::Terracotta, y, rr, .014f, 2);
    }
    if (b.fine()) {
        // Lid with a knob and a lead mending clamp across a crack.
        b.lathe(M::Terracotta, at({0, H - .02f, 0}), {{R * .58f, 0}, {R * .6f, .02f}, {R * .4f, .05f}, {.04f, .07f}, {.05f, .1f}, {0, .11f}}, b.rs(), 3);
        b.dye = {.55f, .55f, .58f};
        b.box(M::Iron, {0, H * .5f, R * .98f}, {.05f, .012f, .01f}, 4);
        b.dye = {1, 1, 1};
        // Lug handles.
        for (int k = 0; k < 4; ++k) {
            const float a = kTwoPi * k / 4.f + kPi * .25f;
            Frame lug; lug.o = Vec3{dm::cos(a), 0, dm::sin(a)} * (R * .9f) + Vec3{0, H * .72f, 0};
            lug.x = {dm::cos(a), 0, dm::sin(a)}; lug.z = {0, 1, 0}; lug.y = fuhgl::math::cross(lug.z, lug.x);
            b.torus(M::Terracotta, lug, .04f, .012f, 10, 5, 5, -kPi * .5f, kPi * .5f);
        }
    }
    b.cylindrical = true;
    b.socket("mouth", {0, H, 0}, {0, 1, 0});
    b.socket("contents", {0, H * .5f, 0}, {0, 1, 0});
}

void hydria(Builder& b) {
    const float H = b.v(.48f, .08f), R = b.v(.17f, .08f);
    const std::vector<Vec2> prof = b.mid()
        ? std::vector<Vec2>{{0, 0}, {R * .55f, 0}, {R * .55f, .015f}, {R * .45f, .03f}, {R * .7f, H * .15f}, {R * .95f, H * .4f}, {R, H * .55f},
                            {R * .9f, H * .66f}, {R * .45f, H * .74f}, {R * .3f, H * .8f}, {R * .3f, H * .93f}, {R * .55f, H * .98f}, {R * .56f, H}}
        : std::vector<Vec2>{{0, 0}, {R * .6f, 0}, {R, H * .55f}, {R * .3f, H * .8f}, {R * .5f, H}};
    Builder::LatheOpts o; o.capStart = true;
    b.lathe(M::Terracotta, at({}), vessel(prof, .01f, .08f), b.rs(), 1, o);
    if (b.mid()) {
        band(b, M::Terracotta, {}, prof, 0, H * .2f, kBlackGlaze, 2);
        band(b, M::Terracotta, {}, prof, H * .66f, H, kBlackGlaze, 2);
        // Two horizontal side handles and a vertical back handle.
        for (float s : {-1.f, 1.f}) {
            Frame hf; hf.o = {s * R * .92f, H * .55f, 0}; hf.x = {s, 0, 0}; hf.y = {0, 1, 0}; hf.z = {0, 0, s};
            hf.z = fuhgl::math::cross(hf.x, hf.y);
            b.torus(M::Terracotta, hf, .045f, .009f, b.fine() ? 10 : 6, 5, 3, -kPi * .5f, kPi * .5f);
        }
        std::vector<Vec3> back;
        const int n = b.fine() ? 10 : 4;
        for (int i = 0; i <= n; ++i) {
            const float t = static_cast<float>(i) / n;
            back.push_back({0, H * (.95f - .3f * t) + .03f * dm::sin(kPi * t), -(R * .45f + (R * .55f) * dm::sin(kPi * .5f * t) + .03f * dm::sin(kPi * t))});
        }
        b.tube(M::Terracotta, back, {.014f}, b.rs(3), 4);
    }
    if (b.fine()) {
        // Black-figure frieze: glazed panel with lighter tongues and dots.
        band(b, M::Terracotta, {}, prof, H * .35f, H * .37f, kBlackGlaze, 5);
        band(b, M::Terracotta, {}, prof, H * .52f, H * .54f, kBlackGlaze, 5);
        for (int k = 0; k < 18; ++k) {
            const float a = kTwoPi * k / 18.f;
            const float rr = R * .99f;
            b.dye = kBlackGlaze;
            b.obox(M::Terracotta, rotY(Vec3{rr * dm::cos(a), H * .445f, rr * dm::sin(a)}, -a + kPi * .5f), {.012f, .03f + .012f * (k % 2), .003f}, 6);
        }
        b.dye = {1, 1, 1};
    }
    b.cylindrical = true;
    b.socket("mouth", {0, H, 0}, {0, 1, 0});
    b.socket("grip", {0, H * .7f, -R - .03f}, {0, 0, -1});
}

void arca(Builder& b) {
    const float W = b.v(.95f, .08f), D = b.v(.55f, .08f), Hb = b.v(.5f, .06f), y0 = .06f;
    b.box(M::Wood, {0, (y0 + Hb) * .5f, 0}, {W * .5f, (Hb - y0) * .5f, D * .5f}, 1);
    for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f}) {
        if (b.mid()) paw(b, M::Bronze, {sx * (W * .5f - .05f), 0, sz * (D * .5f - .05f)}, .035f, Vec3{sx * .5f, 0, sz}, 2);
        else b.box(M::Bronze, {sx * (W * .5f - .05f), y0 * .5f, sz * (D * .5f - .05f)}, {.04f, y0 * .5f, .04f}, 2);
    }
    const float fz = D * .5f + .004f;
    if (b.mid()) {
        // Bronze cladding grid with stud rows.
        for (float s : {-1.f, 1.f}) {
            for (float y : {y0 + .02f, Hb - .02f}) b.box(M::Bronze, {0, y, s * fz}, {W * .5f + .004f, .02f, .004f}, 3);
            for (int k = 0; k <= 4; ++k) b.box(M::Bronze, {-W * .5f + .02f + k * (W - .04f) / 4.f, (y0 + Hb) * .5f, s * fz}, {.018f, (Hb - y0) * .5f, .004f}, 3);
            if (b.fine()) for (int k = 0; k < 4; ++k) for (int r = 0; r < 3; ++r) {
                const float cx = -W * .5f + .02f + (k + .5f) * (W - .04f) / 4.f, cy = y0 + .05f + r * (Hb - y0 - .1f) * .5f;
                b.stud(M::Bronze, {cx, cy, s * (fz + .002f)}, {0, 0, s}, .012f, 4);
            }
        }
        for (float s : {-1.f, 1.f}) {
            // Lion-head side handles.
            b.cyl(M::Bronze, {s * (W * .5f), Hb - .12f, 0}, {s * (W * .5f + .012f), Hb - .12f, 0}, .04f, .035f, b.rs(2), 5);
            if (b.fine()) b.stud(M::Gold, {s * (W * .5f + .012f), Hb - .12f, 0}, {s, 0, 0}, .022f, 5);
            b.torus(M::Bronze, rotZ({s * (W * .5f + .02f), Hb - .17f, 0}, kPi * .5f), .045f, .006f, b.rs(), 5, 6);
        }
    }
    if (b.fine()) {
        // Lock plate with keyhole.
        b.box(M::Bronze, {0, Hb - .08f, fz + .006f}, {.06f, .05f, .004f}, 7);
        b.dye = {.15f, .15f, .15f};
        b.box(M::Bronze, {0, Hb - .085f, fz + .0105f}, {.005f, .014f, .001f}, 8);
        b.dye = {1, 1, 1};
        meander(b, M::Gold, {-W * .5f + .03f, y0 + .05f, fz + .002f}, W * .3f, .04f, 1.f, 9);
    }
    b.part("lid", PropJoint::Hinge, {0, Hb, -D * .5f}, {-1, 0, 0}, 0.f, 1.9f);
    b.box(M::Wood, {0, Hb + .025f, 0}, {W * .5f + .015f, .025f, D * .5f + .015f}, 10);
    if (b.mid()) {
        b.box(M::Wood, {0, Hb + .07f, 0}, {W * .5f - .04f, .02f, D * .5f - .04f}, 11);
        b.box(M::Bronze, {0, Hb + .025f, D * .5f + .019f}, {W * .5f + .015f, .02f, .004f}, 12);
    }
    if (b.fine()) {
        b.box(M::Bronze, {0, Hb + .1f, 0}, {.12f, .01f, .08f}, 13);
        b.stud(M::Gold, {0, Hb + .11f, 0}, {0, 1, 0}, .03f, 14);
        for (float s : {-1.f, 1.f}) b.cyl(M::Bronze, {s * W * .3f - .04f, Hb + .01f, -D * .5f - .01f}, {s * W * .3f + .04f, Hb + .01f, -D * .5f - .01f}, .012f, .012f, 8, 15);
        b.box(M::Bronze, {0, Hb - .01f, D * .5f + .025f}, {.025f, .05f, .004f}, 16);
    }
    b.socket("interaction", {0, Hb * .7f, D * .5f + .1f});
    b.socket("lock", {0, Hb - .08f, fz + .01f});
    b.socket("contents", {0, .15f, 0}, {0, 1, 0});
}

void basket(Builder& b) {
    const float R = b.v(.22f, .1f), H = b.v(.26f, .1f), Rb = R * .72f;
    // Coiled wicker: stacked rings flaring outward; LOD >= 1 a single shell.
    b.dye = {1.f, .92f, .78f};
    if (b.fine()) {
        const int rows = 12;
        for (int i = 0; i < rows; ++i) {
            const float t = (i + .5f) / rows;
            b.torus(M::Straw, at({0, .012f + (H - .024f) * t, 0}), Rb + (R - Rb) * t, H / rows * .62f, b.rs() * 2, 4, 1 + i % 3);
        }
        // Stakes between the coils.
        for (int k = 0; k < 16; ++k) {
            const float a = kTwoPi * k / 16.f;
            const Vec3 d{dm::cos(a), 0, dm::sin(a)};
            b.beam(M::Straw, d * (Rb + .012f) + Vec3{0, .01f, 0}, d * (R + .012f) + Vec3{0, H - .01f, 0}, .004f, .003f, 4, Vec3{-d.z, 0, d.x});
        }
    } else {
        b.lathe(M::Straw, at({}), {{Rb, 0}, {R, H}, {R - .015f, H}, {Rb - .015f, .02f}, {0, .02f}}, b.rs(), 1);
    }
    Builder::LatheOpts cap; cap.capStart = true;
    b.lathe(M::Straw, at({}), {{0, 0}, {Rb, 0}, {Rb, .012f}}, b.rs(), 2, cap);
    b.torus(M::Straw, at({0, H, 0}), R + .003f, .014f, b.rs() * (b.fine() ? 2 : 1), b.mid() ? 5 : 4, 3);
    // Two arched handles.
    if (b.mid()) for (float s : {-1.f, 1.f}) {
        std::vector<Vec3> h;
        const int n = b.fine() ? 10 : 4;
        for (int i = 0; i <= n; ++i) {
            const float a = kPi * i / n;
            h.push_back({s * R, H + .07f * dm::sin(a), .08f * dm::cos(a)});
        }
        b.tube(M::Straw, h, {.008f}, 5, 5);
    }
    b.dye = {1, 1, 1};
    // Contents: grain heap and a few loaves/fruit.
    if (b.mid()) {
        b.dye = {1.05f, .9f, .55f};
        Builder::LatheOpts g; g.capStart = true; g.wobble = .12f;
        b.lathe(M::Straw, at({0, H - .04f, 0}), {{R - .01f, 0}, {R * .7f, .03f}, {0, .05f}}, b.rs(), 6, g);
        b.dye = {1, 1, 1};
    }
    if (b.fine()) {
        b.dye = {.55f, .3f, .18f};
        for (int k = 0; k < 3; ++k) {
            const float a = kTwoPi * k / 3.f + .5f;
            Builder::LatheOpts loaf; loaf.capStart = true;
            b.lathe(M::Cloth, at({R * .4f * dm::cos(a), H, R * .4f * dm::sin(a)}), {{.045f, 0}, {.05f, .015f}, {.035f, .035f}, {0, .042f}}, 10, 7 + k, loaf);
        }
        b.dye = {1, 1, 1};
    }
    b.cylindrical = true;
    b.socket("grip", {0, H + .07f, 0}, {0, 1, 0});
    b.socket("contents", {0, H * .5f, 0}, {0, 1, 0});
}

// ---------------------------------------------------------------- lighting
void oilLampProp(Builder& b) {
    const float s = b.v(1.6f, .1f);
    oilLamp(b, M::Terracotta, {0, 0, 0}, s, 0, 1);
    if (b.fine()) {
        // A second, unlit lamp? No: a small bronze trimming needle on a chain.
        b.cyl(M::Bronze, {-.07f * s, .004f, .03f * s}, {.02f * s, .004f, .05f * s}, .0025f, .0015f, 5, 2);
    }
    b.light({.068f * s, .027f * s + .04f, 0}, .5f, 3.f);
    b.socket("light", {.068f * s, .027f * s + .03f, 0}, {0, 1, 0});
    b.socket("grip", {-.055f * s, .03f * s, 0}, {-1, 0, 0});
}

void candelabrum(Builder& b) {
    const float H = b.v(1.3f, .06f), R = b.v(.2f, .1f);
    // Tripod base: three curved legs on lion paws.
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        std::vector<Vec3> leg;
        const int n = b.fine() ? 10 : b.mid() ? 4 : 1;
        for (int i = 0; i <= n; ++i) {
            const float t = static_cast<float>(i) / n;
            leg.push_back(d * (R * (1.f - t) + .02f * t) + Vec3{0, .045f + .16f * t + .05f * dm::sin(kPi * t), 0});
        }
        b.tube(M::Bronze, leg, {.016f, .02f}, b.rs(2), 1);
        if (b.mid()) paw(b, M::Bronze, d * R, .028f, d, 2);
        else b.cyl(M::Bronze, d * R, d * R + Vec3{0, .045f, 0}, .025f, .02f, 5, 2);
        if (b.fine()) {
            // Palmette between legs.
            const float a2 = a + kPi / 3.f;
            const Vec3 d2{dm::cos(a2), 0, dm::sin(a2)};
            b.prism(M::Bronze, rotY(d2 * (R * .45f) + Vec3{0, .09f, 0}, -a2 + kPi * .5f), {{-.04f, 0}, {.04f, 0}, {.03f, .05f}, {0, .08f}, {-.03f, .05f}}, .003f, 3);
        }
    }
    // Knotted shaft.
    std::vector<Vec2> shaft{{0, .025f}};
    if (b.fine()) {
        for (int k = 1; k <= 8; ++k) {
            const float t = k / 9.f;
            shaft.push_back({t - .012f, .014f}); shaft.push_back({t, .019f}); shaft.push_back({t + .012f, .014f});
        }
    }
    shaft.push_back({1, .013f});
    b.turned(M::Bronze, {0, .2f, 0}, {0, H - .12f, 0}, shaft, b.rs(2), 4);
    if (b.fine()) b.turned(M::Bronze, {0, .14f, 0}, {0, .24f, 0}, {{0, .02f}, {.3f, .045f}, {.6f, .03f}, {1, .02f}}, b.rs(), 5);
    // Calyx capital and lamp disc.
    Builder::LatheOpts caps; caps.capStart = caps.capEnd = true;
    b.lathe(M::Bronze, at({0, H - .12f, 0}), b.mid() ? std::vector<Vec2>{{.014f, 0}, {.03f, .03f}, {.06f, .07f}, {.065f, .09f}, {.02f, .1f}}
                                                     : std::vector<Vec2>{{.014f, 0}, {.06f, .09f}, {.02f, .1f}}, b.rs(), 6, caps);
    b.lathe(M::Bronze, at({0, H - .02f, 0}), {{.07f, 0}, {.09f, .006f}, {.092f, .016f}, {.082f, .02f}}, b.rs(), 7, caps);
    if (b.fine()) for (int k = 0; k < 8; ++k) {
        const float a = kTwoPi * k / 8.f;
        b.prism(M::Bronze, rotY({.045f * dm::cos(a), H - .07f, .045f * dm::sin(a)}, -a + kPi * .5f), {{-.015f, 0}, {.015f, 0}, {0, .05f}}, .002f, 8);
    }
    oilLamp(b, M::Bronze, {0, H, 0}, 1.f, kPi * .25f, 9);
    const Vec3 tip = Vec3{.068f * dm::cos(kPi * .25f), .027f + .04f, -.068f * dm::sin(kPi * .25f)} + Vec3{0, H, 0};
    b.light(tip, 1.f, 5.f);
    b.cylindrical = true;
    b.socket("light", tip, {0, 1, 0});
    b.socket("grip", {0, H * .5f, 0}, {0, 1, 0});
}

void laterna(Builder& b) {
    const float R = b.v(.085f, .08f), H = b.v(.32f, .08f), fy = .02f, h = H - .12f;
    Builder::LatheOpts caps; caps.capStart = caps.capEnd = true;
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        b.turned(M::Bronze, {R * .8f * dm::cos(a), 0, R * .8f * dm::sin(a)}, {R * .8f * dm::cos(a), fy, R * .8f * dm::sin(a)}, {{0, .008f}, {.5f, .013f}, {1, .009f}}, 8, 1);
    }
    b.lathe(M::Bronze, at({0, fy, 0}), {{R + .01f, 0}, {R + .015f, .01f}, {R + .01f, .02f}}, b.rs(), 2, caps);
    // Horn cylinder between three posts.
    Builder::LatheOpts horn; horn.capEnd = true;
    b.lathe(M::Horn, at({0, fy + .02f, 0}), {{R - .002f, 0}, {R - .002f, h}}, b.rs(), 3, horn);
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi / 6.f;
        b.cyl(M::Bronze, {R * dm::cos(a), fy + .02f, R * dm::sin(a)}, {R * dm::cos(a), fy + .02f + h, R * dm::sin(a)}, .006f, .006f, 6, 4);
    }
    if (b.mid()) for (float y : {fy + .02f + h * .5f}) b.torus(M::Bronze, at({0, y, 0}), R, .004f, b.rs(), 4, 5);
    // Domed lid with vents, finial and a bail handle.
    const float yl = fy + .02f + h;
    b.lathe(M::Bronze, at({0, yl, 0}), b.mid() ? std::vector<Vec2>{{R + .012f, 0}, {R + .012f, .01f}, {R * .85f, .04f}, {R * .5f, .07f}, {R * .2f, .085f}, {.01f, .09f}}
                                               : std::vector<Vec2>{{R + .01f, 0}, {.01f, .09f}}, b.rs(), 6, caps);
    if (b.fine()) {
        for (int k = 0; k < 10; ++k) {
            const float a = kTwoPi * k / 10.f;
            b.dye = {.2f, .2f, .2f};
            b.obox(M::Bronze, rotY({R * .72f * dm::cos(a), yl + .05f, R * .72f * dm::sin(a)}, -a), {.004f, .008f, .002f}, 7);
        }
        b.dye = {1, 1, 1};
        b.turned(M::Bronze, {0, yl + .088f, 0}, {0, yl + .12f, 0}, {{0, .01f}, {.4f, .018f}, {1, .004f}}, 8, 8);
    }
    std::vector<Vec3> bail;
    const int n = b.fine() ? 12 : 4;
    for (int i = 0; i <= n; ++i) {
        const float a = kPi * i / n;
        bail.push_back({(R + .02f) * dm::cos(a), yl + .02f + .12f * dm::sin(a), 0});
    }
    b.tube(M::Bronze, bail, {.004f}, 5, 9);
    oilLamp(b, M::Bronze, {0, fy + .02f, 0}, .8f, 0, 10);
    const Vec3 tip{.068f * .8f, fy + .02f + .027f * .8f + .03f, 0};
    b.light(tip, .7f, 4.f);
    b.cylindrical = true;
    b.socket("hang", {0, yl + .14f, 0}, {0, 1, 0});
    b.socket("light", tip, {0, 1, 0});
}

void tripodBrazier(Builder& b) {
    const float H = b.v(.85f, .06f), R = b.v(.3f, .1f);
    // Shallow bowl with a beaded rim.
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    b.lathe(M::Bronze, at({}), {{R * .3f, H - .1f}, {R * .75f, H - .07f}, {R, H}, {R + .02f, H}, {R + .02f, H + .015f}, {R - .01f, H + .015f},
                                {R * .72f, H - .055f}, {R * .3f, H - .085f}}, b.fine() ? b.rs() * 2 : b.rs(), 1, o);
    if (b.fine()) for (int k = 0; k < 24; ++k) {
        const float a = kTwoPi * k / 24.f;
        b.stud(M::Gold, {(R + .02f) * dm::cos(a), H + .015f, (R + .02f) * dm::sin(a)}, {0, 1, 0}, .007f, 2);
    }
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        // Tall S-leg from the rim to a hoofed foot, with a satyr mask boss.
        std::vector<Vec3> leg;
        const int n = b.fine() ? 14 : b.mid() ? 6 : 1;
        for (int i = 0; i <= n; ++i) {
            const float t = static_cast<float>(i) / n;
            leg.push_back(d * (R * .95f + .06f * dm::sin(kPi * t * 2.f) - R * .2f * t) + Vec3{0, H - (H - .05f) * t, 0});
        }
        b.tube(M::Bronze, leg, {.014f, .018f, .013f}, b.rs(2), 3);
        if (b.mid()) paw(b, M::Bronze, leg.back() - Vec3{0, .05f, 0}, .028f, d, 4);
        else b.cyl(M::Bronze, leg.back() - Vec3{0, .05f, 0}, leg.back(), .025f, .015f, 5, 4);
        if (b.fine()) {
            b.stud(M::Gold, leg[1] + d * .015f, d, .025f, 5);
            // Cross struts between the legs.
            const float a2 = a + kTwoPi / 3.f;
            const Vec3 d2{dm::cos(a2), 0, dm::sin(a2)};
            const float y = H * .35f;
            const Vec3 p0 = d * (R * .86f) + Vec3{0, y, 0}, p1 = d2 * (R * .86f) + Vec3{0, y, 0};
            b.cyl(M::Bronze, p0, p1, .006f, .006f, 6, 6);
            b.stud(M::Bronze, (p0 + p1) * .5f, fuhgl::math::normalize(d + d2), .014f, 6);
        }
    }
    if (b.mid()) {
        const int coals = b.fine() ? 22 : 6;
        for (int i = 0; i < coals; ++i) {
            const float a = kTwoPi * b.hashUnit(100 + i, 1), rad = R * .62f * std::sqrt(b.hashUnit(100 + i, 2));
            const float s = .025f + .025f * b.hashUnit(100 + i, 3);
            const bool glowing = b.p.lit && b.hashUnit(100 + i, 5) < .35f;
            b.dye = glowing ? Vec3{3.2f, 1.2f, .5f} : Vec3{.22f, .2f, .19f};
            b.obox(M::Stone, rotY({rad * dm::cos(a), H - .06f + .03f * (1.f - rad / R), rad * dm::sin(a)}, a), {s, s * .7f, s * .8f}, 100 + i);
        }
        b.dye = {1, 1, 1};
        for (int i = 0; i < (b.fine() ? 4 : 2); ++i) {
            const float a = kTwoPi * i / (b.fine() ? 4.f : 2.f) + .3f;
            b.flame({R * .25f * dm::cos(a), H - .04f, R * .25f * dm::sin(a)}, .18f + .06f * b.p.variation * b.hashUnit(200 + i, 1));
        }
    } else {
        b.flame({0, H - .04f, 0}, .25f);
    }
    b.light({0, H + .15f, 0}, 1.8f, 6.f);
    b.cylindrical = true;
    b.socket("fuel", {0, H - .03f, 0}, {0, 1, 0});
    b.socket("light", {0, H + .15f, 0}, {0, 1, 0});
}

void polycandelon(Builder& b) {
    const float R = b.v(.26f, .1f), Hc = b.v(.85f, .1f), y = .06f;
    // Pierced bronze ring with spokes, cup lamps hanging below the ring holes.
    b.torus(M::Bronze, at({0, y + .02f, 0}), R, .012f, b.rs() * 2, b.mid() ? 6 : 4, 1);
    b.torus(M::Bronze, at({0, y + .02f, 0}), R * .45f, .01f, b.rs(), 5, 1);
    for (int k = 0; k < 6; ++k) {
        const float a = kTwoPi * k / 6.f + kPi / 6.f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        b.beam(M::Bronze, d * (R * .45f) + Vec3{0, y + .02f, 0}, d * R + Vec3{0, y + .02f, 0}, .006f, .01f, 2, {0, 1, 0});
        if (b.fine()) {
            // Openwork cross on each spoke.
            const Vec3 m = d * (R * .72f) + Vec3{0, y + .02f, 0};
            b.beam(M::Bronze, m - Vec3{-d.z, 0, d.x} * .025f, m + Vec3{-d.z, 0, d.x} * .025f, .005f, .009f, 3, {0, 1, 0});
        }
    }
    for (int k = 0; k < 6; ++k) {
        const float a = kTwoPi * k / 6.f;
        const Vec3 c = Vec3{dm::cos(a), 0, dm::sin(a)} * R;
        Builder::LatheOpts cup; cup.capStart = true;
        b.lathe(M::Bronze, at(c), b.mid() ? std::vector<Vec2>{{0, 0}, {.008f, 0}, {.02f, .03f}, {.035f, .07f}, {.04f, .085f}, {.034f, .085f}, {.028f, .07f}, {0, .065f}}
                                          : std::vector<Vec2>{{0, 0}, {.04f, .085f}, {0, .085f}}, b.rs(2), 4, cup);
        if (b.mid()) b.torus(M::Bronze, at(c + Vec3{0, .085f, 0}), .042f, .004f, b.rs(2), 4, 5);
        b.dye = {.12f, .1f, .08f};
        if (b.fine()) b.cyl(M::Rope, c + Vec3{0, .06f, 0}, c + Vec3{0, .09f, 0}, .002f, .0015f, 4, 6);
        b.dye = {1, 1, 1};
        b.flame(c + Vec3{0, .09f, 0}, .05f);
        char name[16];
        std::snprintf(name, sizeof name, "light_%d", k);
        b.socket(name, c + Vec3{0, .12f, 0}, {0, 1, 0});
    }
    // Three chains to a suspension ring and hook.
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi / 6.f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        const Vec3 from = d * (R * .45f) + Vec3{0, y + .03f, 0}, to{0, Hc - .08f, 0};
        if (b.fine()) {
            const float len = fuhgl::math::length(to - from);
            const int links = static_cast<int>(len / .04f);
            const Vec3 dir = (to - from) / len;
            for (int i = 0; i < links; ++i) {
                const Frame f = along(from + dir * (.04f * (i + .5f)), dir, d);
                Frame link; link.o = f.o; link.x = f.y; link.z = (i % 2) ? f.x : f.z;
                link.y = fuhgl::math::cross(link.z, link.x);
                b.torus(M::Bronze, link, .016f, .003f, 6, 4, 7);
            }
        } else {
            b.cyl(M::Bronze, from, to, .004f, .004f, 4, 7);
        }
    }
    b.turned(M::Bronze, {0, Hc - .1f, 0}, {0, Hc - .04f, 0}, {{0, .01f}, {.5f, .025f}, {1, .012f}}, b.rs(2), 8);
    if (b.mid()) {
        std::vector<Vec3> hook = Builder::spiral({0, Hc - .01f, .02f}, {0, 0, -1}, {0, 1, 0}, .03f, .025f, kPi, kTwoPi * 1.25f, 10);
        hook.insert(hook.begin(), {0, Hc - .04f, 0});
        b.tube(M::Bronze, hook, {.005f}, 5, 9);
    }
    b.light({0, y + .2f, 0}, 1.4f, 6.f);
    b.socket("hang", {0, Hc + .03f, 0}, {0, 1, 0});
}

// ---------------------------------------------------------------- PA-2d additions
void cartibulum(Builder& b) {
    // Roman marble side table: thick slab on two carved end supports.
    const float W = b.v(1.2f, .08f), D = b.v(.6f, .08f), H = b.v(.8f, .04f), t = .055f;
    for (float sx : {-1.f, 1.f}) {
        const float x = sx * (W * .5f - .16f);
        b.box(M::Marble, {x, .035f, 0}, {.08f, .035f, D * .42f}, 1);
        Frame f; f.o = {x, 0, 0}; f.x = {0, 0, 1}; f.y = {0, 1, 0}; f.z = {-1, 0, 0};
        b.prism(M::Marble, f, {{-D * .3f, .07f}, {D * .3f, .07f}, {D * .4f, H - t}, {-D * .4f, H - t}}, .045f, 2);
        if (b.mid()) {
            // Volute scrolls at the top corners of each support.
            for (float sz : {-1.f, 1.f})
                b.cyl(M::Marble, {x - .05f, H - t - .06f, sz * D * .36f}, {x + .05f, H - t - .06f, sz * D * .36f}, .05f, .05f, b.rs(2), 3);
        }
        if (b.fine()) {
            for (float sz : {-1.f, 1.f}) {
                paw(b, M::Marble, {x, .07f, sz * D * .34f}, .04f, {0, 0, sz}, 4);
                b.dye = {.8f, .78f, .72f};
                b.torus(M::Marble, Frame{{x - .047f, H - t - .06f, sz * D * .36f}, {0, 0, 1}, {-1, 0, 0}, {0, -1, 0}}, .032f, .006f, 16, 4, 5);
                b.dye = {1, 1, 1};
            }
            // Acanthus-like fluting down the support faces.
            for (float side : {-1.f, 1.f}) for (int k = -2; k <= 2; ++k)
                b.box(M::Marble, {x + side * .047f, H * .5f, k * D * .06f}, {.003f, H * .3f, .008f}, 6);
        }
    }
    // Stretcher, slab with a molded underside and a bronze meander inlay on the front.
    if (b.mid()) b.box(M::Marble, {0, .1f, 0}, {W * .5f - .16f, .025f, .04f}, 7);
    b.box(M::Marble, {0, H - t * .5f, 0}, {W * .5f, t * .5f, D * .5f}, 8);
    if (b.mid()) b.box(M::Marble, {0, H - t - .01f, 0}, {W * .5f - .03f, .012f, D * .5f - .03f}, 9);
    meander(b, M::Bronze, {-W * .5f + .05f, H - t * .5f, D * .5f}, W - .1f, t * .7f, 1.f, 10);
    b.socket("surface", {0, H, 0}, {0, 1, 0});
}

void ara(Builder& b) {
    // Roman altar: plinth, die, cornice, bolsters (pulvini) and a bronze patera on top.
    const float W = b.v(.6f, .1f), D = b.v(.5f, .1f), H = b.v(.95f, .08f);
    b.box(M::Stone, {0, .06f, 0}, {W * .5f + .06f, .06f, D * .5f + .06f}, 1);
    if (b.mid()) b.box(M::Stone, {0, .14f, 0}, {W * .5f + .03f, .025f, D * .5f + .03f}, 2);
    const float y0 = .12f, y1 = H - .18f;
    b.box(M::Marble, {0, (y0 + y1) * .5f, 0}, {W * .5f, (y1 - y0) * .5f, D * .5f}, 3);
    if (b.mid()) b.box(M::Stone, {0, y1 + .015f, 0}, {W * .5f + .02f, .02f, D * .5f + .02f}, 2);
    b.box(M::Stone, {0, H - .12f, 0}, {W * .5f + .045f, .045f, D * .5f + .045f}, 4);
    b.box(M::Stone, {0, H - .05f, 0}, {W * .5f - .05f, .028f, D * .5f - .05f}, 5);
    for (float sx : {-1.f, 1.f})
        b.cyl(M::Stone, {sx * (W * .5f - .02f), H - .04f, -D * .5f - .02f}, {sx * (W * .5f - .02f), H - .04f, D * .5f + .02f}, .065f, .065f, b.rs(2), 6);
    if (b.fine()) {
        // Rosettes on the bolster ends, a hanging garland with ribbons on the front face.
        for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
            b.stud(M::Stone, {sx * (W * .5f - .02f), H - .04f, sz * (D * .5f + .02f)}, {0, 0, sz}, .03f, 7);
        Frame g; g.o = {0, y1 - .08f, D * .5f + .012f}; g.x = {1, 0, 0}; g.y = {0, 0, -1}; g.z = {0, 1, 0};
        b.torus(M::Stone, g, W * .32f, .02f, 20, 5, 8, kPi, kTwoPi);
        for (float sx : {-1.f, 1.f}) {
            b.stud(M::Stone, {sx * W * .32f, y1 - .08f, D * .5f}, {0, 0, 1}, .025f, 9);
            b.box(M::Stone, {sx * W * .32f, y1 - .15f, D * .5f + .004f}, {.006f, .06f, .004f}, 9);
        }
        b.dye = {.9f, .88f, .82f};
        b.box(M::Marble, {0, (y0 + y1) * .5f + .06f, D * .5f + .002f}, {W * .3f, .06f, .002f}, 10); // inscription panel
        b.dye = {1, 1, 1};
    }
    Builder::LatheOpts o; o.capStart = true;
    b.lathe(M::Bronze, at({0, H - .022f, 0}), {{0, 0}, {.07f, .004f}, {.11f, .018f}, {.115f, .024f}, {.105f, .022f}, {.065f, .01f}, {0, .007f}}, b.rs(), 11, o);
    b.socket("offering", {0, H, 0}, {0, 1, 0});
}

void libra(Builder& b) {
    // Standing bronze balance: base, stem, beam with a pointer, two pans on cords.
    const float H = b.v(.58f, .08f), L = b.v(.32f, .1f), Rp = b.v(.09f, .1f);
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    b.lathe(M::Bronze, at({}), {{.11f, 0}, {.11f, .018f}, {.07f, .032f}, {.025f, .05f}}, b.rs(), 1, o);
    b.turned(M::Bronze, {0, .04f, 0}, {0, H, 0}, b.fine() ? std::vector<Vec2>{{0, .016f}, {.1f, .01f}, {.5f, .009f}, {.53f, .016f},
                                                                              {.56f, .009f}, {.95f, .008f}, {1, .014f}}
                                                         : std::vector<Vec2>{{0, .014f}, {1, .009f}}, b.rs(2), 2);
    b.box(M::Bronze, {0, H + .01f, 0}, {.015f, .02f, .012f}, 3);
    b.cyl(M::Bronze, {-L, H + .01f, 0}, {L, H + .01f, 0}, .006f, .006f, b.rs(3), 4);
    if (b.mid()) b.cyl(M::Bronze, {0, H + .03f, 0}, {0, H + .11f, 0}, .005f, .001f, b.rs(3), 5);
    const float yPan = H - .34f;
    for (float s : {-1.f, 1.f}) {
        const Vec3 hook{s * L, H + .005f, 0};
        if (b.mid()) b.torus(M::Bronze, rotX(hook, kPi * .5f), .012f, .003f, 8, 4, 6);
        b.lathe(M::Bronze, at({s * L, yPan, 0}), {{0, 0}, {Rp * .7f, .008f}, {Rp, .03f}, {Rp * .95f, .032f}, {Rp * .65f, .013f}, {0, .007f}}, b.rs(), 7, o);
        for (int k = 0; k < 3; ++k) {
            const float a = kTwoPi * k / 3.f + kPi * .5f;
            b.cyl(M::Rope, hook - Vec3{0, .012f, 0}, {s * L + Rp * .93f * dm::cos(a), yPan + .03f, Rp * .93f * dm::sin(a)}, .0015f, .0015f, 4, 8);
        }
    }
    if (b.fine()) for (int k = 0; k < 3; ++k) {
        // Stacked weights in the left pan.
        const float r = .025f - k * .006f;
        b.cyl(M::Bronze, {-L, yPan + .012f + k * .012f, 0}, {-L, yPan + .024f + k * .012f, 0}, r, r, 10, 9);
    }
    b.cylindrical = true;
    b.socket("pan_left", {-L, yPan + .02f, 0}, {0, 1, 0});
    b.socket("pan_right", {L, yPan + .02f, 0}, {0, 1, 0});
    b.socket("grip", {0, H * .6f, 0}, {0, 1, 0});
}

void krater(Builder& b) {
    // Volute krater: footed mixing bowl with a wide mouth and scrolled handles.
    const float H = b.v(.62f, .08f), R = b.v(.22f, .08f);
    const std::vector<Vec2> prof = b.detail == 2
        ? std::vector<Vec2>{{0, 0}, {.08f, 0}, {.045f, .07f}, {R, H * .5f}, {R * .85f, H * .72f}, {R * 1.02f, H}}
        : std::vector<Vec2>{{0, 0}, {.08f, 0}, {.085f, .015f}, {.06f, .025f}, {.04f, .05f}, {.042f, .08f}, {.06f, .095f},
                            {R * .55f, H * .2f}, {R * .88f, H * .36f}, {R, H * .48f}, {R * .96f, H * .6f}, {R * .86f, H * .68f},
                            {R * .82f, H * .78f}, {R * .9f, H * .92f}, {R * 1.02f, H * .98f}, {R * 1.04f, H}};
    Builder::LatheOpts o; o.capStart = true;
    b.lathe(M::Terracotta, at({}), vessel(prof, .012f, H * .55f), b.rs(), 1, o);
    if (b.mid()) for (float s : {-1.f, 1.f}) {
        // Handles from the shoulder up past the rim.
        const int n = b.fine() ? 8 : 3;
        std::vector<Vec3> h;
        for (int i = 0; i <= n; ++i) {
            const float t = static_cast<float>(i) / n;
            h.push_back({s * (R * .9f + .07f * dm::sin(kPi * .5f * t)), H * (.62f + .42f * t), 0});
        }
        b.tube(M::Terracotta, h, {.013f}, b.rs(3), 2);
        if (b.fine()) {
            auto vol = Builder::spiral({s * (R * .9f + .035f), H * 1.04f, 0}, {s, 0, 0}, {0, 1, 0}, .035f, .008f, 0.f, kTwoPi * .85f, 14);
            b.tube(M::Terracotta, vol, {.01f}, 5, 3);
            b.dye = kBlackGlaze;
            b.cyl(M::Terracotta, {s * (R * .9f + .035f), H * 1.04f, -.012f}, {s * (R * .9f + .035f), H * 1.04f, .012f}, .03f, .03f, 10, 4);
            b.dye = {1, 1, 1};
        }
    }
    if (b.fine()) {
        // Black glaze on the neck and foot, a reserved figure frieze in between.
        band(b, M::Terracotta, {}, prof, H * .7f, H * .98f, kBlackGlaze, 5);
        band(b, M::Terracotta, {}, prof, .02f, H * .16f, kBlackGlaze, 5);
        band(b, M::Terracotta, {}, prof, H * .2f, H * .3f, kBlackGlaze, 5);
        for (int k = 0; k < 8; ++k) {
            const float a = kTwoPi * k / 8.f;
            const Vec3 d{dm::cos(a), 0, dm::sin(a)};
            b.dye = kBlackGlaze;
            b.obox(M::Terracotta, rotY(d * (R * 1.002f) + Vec3{0, H * .44f, 0}, -a), {.004f, .05f, .018f}, 6);
        }
        b.dye = {1, 1, 1};
    }
    b.cylindrical = true;
    b.socket("mouth", {0, H, 0}, {0, 1, 0});
    b.socket("grip", {R * .9f + .07f, H * .85f, 0}, {1, 0, 0});
}

void lampBracket(Builder& b) {
    // Wall bracket (wall plane z = 0) with a lucerna hanging from three chains.
    const float reach = b.v(.24f, .1f), Hp = .26f;
    if (b.fine()) {
        b.prism(M::Bronze, at({0, 0, .005f}), {{0, 0}, {.035f, .03f}, {.04f, Hp - .04f}, {0, Hp}, {-.04f, Hp - .04f}, {-.035f, .03f}}, .005f, 1);
        for (float y : {.03f, Hp - .03f}) b.stud(M::Bronze, {0, y, .01f}, {0, 0, 1}, .007f, 2);
    } else {
        b.box(M::Bronze, {0, Hp * .5f, .005f}, {.035f, Hp * .5f, .005f}, 1);
    }
    std::vector<Vec3> arm;
    const int n = b.fine() ? 12 : b.mid() ? 5 : 2;
    for (int i = 0; i <= n; ++i) {
        const float t = static_cast<float>(i) / n;
        arm.push_back({0, .08f + (Hp - .02f) * (1.f - dm::cos(kPi * .5f * t)), .01f + reach * dm::sin(kPi * .5f * t)});
    }
    b.tube(M::Bronze, arm, {.008f}, b.rs(3), 3);
    const Vec3 tip = arm.back();
    if (b.mid()) b.turned(M::Bronze, tip, tip + Vec3{0, .05f, 0}, {{0, .01f}, {.4f, .016f}, {1, .002f}}, b.rs(3), 4);
    if (b.fine()) {
        auto curl = Builder::spiral({0, .12f, .05f}, {0, 0, 1}, {0, -1, 0}, .03f, .008f, -kPi * .3f, kTwoPi * .8f, 14);
        b.tube(M::Bronze, curl, {.005f}, 5, 5);
    }
    const float s = 1.3f, yL = .1f;
    const Vec3 lamp{0, yL, tip.z};
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        b.cyl(M::Bronze, tip - Vec3{0, .01f, 0}, lamp + Vec3{.04f * s * dm::cos(a), .03f * s, .04f * s * dm::sin(a)}, .002f, .002f, 4, 6);
    }
    oilLamp(b, M::Bronze, lamp, s, -kPi * .5f, 7);
    const Vec3 lp = lamp + Vec3{0, .027f * s + .04f, .068f * s};
    b.light(lp, .6f, 3.5f);
    b.socket("mount", {0, Hp * .5f, 0}, {0, 0, -1});
    b.socket("light", lp, {0, 1, 0});
}

void build(Builder& b, K kind) {
    switch (kind) {
    case K::Klismos: klismos(b); break;
    case K::SellaCurulis: sellaCurulis(b); break;
    case K::Kline: kline(b); break;
    case K::TripodTable: tripodTable(b); break;
    case K::Throne: throne(b); break;
    case K::Armarium: armarium(b); break;
    case K::PanelDoor: panelDoor(b); break;
    case K::TempleDoor: templeDoor(b); break;
    case K::Hatch: hatch(b); break;
    case K::LatticeGate: latticeGate(b); break;
    case K::Sickle: sickle(b); break;
    case K::Dolabra: dolabra(b); break;
    case K::Hoe: hoe(b); break;
    case K::Trident: trident(b); break;
    case K::Quern: quern(b); break;
    case K::Amphora: amphora(b); break;
    case K::Pithos: pithos(b); break;
    case K::Hydria: hydria(b); break;
    case K::Arca: arca(b); break;
    case K::Basket: basket(b); break;
    case K::OilLamp: oilLampProp(b); break;
    case K::Candelabrum: candelabrum(b); break;
    case K::Laterna: laterna(b); break;
    case K::TripodBrazier: tripodBrazier(b); break;
    case K::Polycandelon: polycandelon(b); break;
    case K::Cartibulum: cartibulum(b); break;
    case K::Ara: ara(b); break;
    case K::Libra: libra(b); break;
    case K::Krater: krater(b); break;
    case K::LampBracket: lampBracket(b); break;
    }
}

const KindEntry kKinds[kAntiquePropKindCount] = {
    {"klismos", PropFamily::Furniture}, {"sella_curulis", PropFamily::Furniture}, {"kline", PropFamily::Furniture},
    {"tripod_table", PropFamily::Furniture}, {"throne", PropFamily::Furniture}, {"armarium", PropFamily::Furniture},
    {"panel_door", PropFamily::Door}, {"temple_door", PropFamily::Door}, {"hatch", PropFamily::Door},
    {"lattice_gate", PropFamily::Door},
    {"sickle", PropFamily::Tool}, {"dolabra", PropFamily::Tool}, {"hoe", PropFamily::Tool}, {"trident", PropFamily::Tool},
    {"quern", PropFamily::Tool},
    {"amphora", PropFamily::Container}, {"pithos", PropFamily::Container}, {"hydria", PropFamily::Container},
    {"arca", PropFamily::Container}, {"basket", PropFamily::Container},
    {"oil_lamp", PropFamily::Lighting}, {"candelabrum", PropFamily::Lighting}, {"laterna", PropFamily::Lighting},
    {"tripod_brazier", PropFamily::Lighting}, {"polycandelon", PropFamily::Lighting},
    {"cartibulum", PropFamily::Furniture}, {"ara", PropFamily::Furniture}, {"libra", PropFamily::Tool},
    {"krater", PropFamily::Container}, {"lamp_bracket", PropFamily::Lighting},
};
} // namespace

const char* antiquePropKindName(AntiquePropKind kind) { return kindName(kKinds, kAntiquePropKindCount, static_cast<int>(kind)); }
bool antiquePropKindFromName(const char* name, AntiquePropKind& out) {
    int i = 0;
    if (!kindFromName(kKinds, kAntiquePropKindCount, name, i)) return false;
    out = static_cast<AntiquePropKind>(i);
    return true;
}
PropFamily antiquePropFamilyOf(AntiquePropKind kind) { return kindFamily(kKinds, kAntiquePropKindCount, static_cast<int>(kind)); }

bool generateAntiqueProp(const AntiquePropParams& p, AntiquePropData& out, std::string* error) {
    const PropBuildParams bp = buildParams(p);
    const int k = static_cast<int>(p.kind);
    if (k < 0 || k >= kAntiquePropKindCount || !validBuildParams(bp)) return fail(error, "Invalid antique prop parameters");
    AntiquePropData d;
    d.kind = p.kind;
    d.family = antiquePropFamilyOf(p.kind);
    d.id = std::string("antique/") + propFamilyName(d.family) + "/" + antiquePropKindName(p.kind);
    if (!generateWith(bp, d, error, [&](Builder& b) { build(b, p.kind); })) return false;
    out = std::move(d);
    return true;
}

} // namespace fuhglgraphics::procedural
