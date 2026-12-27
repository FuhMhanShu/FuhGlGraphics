// PA-2b standalone medieval props: furniture, doors, tools, containers and lighting.
// CPU only; geometry primitives in prop_builder_internal.hpp.
#include "fuhglgraphics/procedural/medieval_props.hpp"
#include "prop_builder_internal.hpp"

#include <cstring>

namespace fuhglgraphics::procedural {
namespace {
using namespace propgen;
using fuhgl::math::Vec2;
using fuhgl::math::Vec3;
using fuhgl::render::MeshData;
namespace dm = fuhglgraphics::math::dmath;
using M = PropMaterial;
using K = MedievalPropKind;

// ---------------------------------------------------------------- furniture
void trestleTable(Builder& b) {
    const float L = b.v(1.8f, .15f), D = b.v(.8f, .12f), H = b.v(.76f, .05f), t = .05f;
    const int planks = b.detail == 2 ? 1 : 3;
    const float cleat = b.mid() ? .06f : 0.f, pw = D / planks, gap = b.fine() ? .004f : 0.f;
    for (int i = 0; i < planks; ++i) {
        const float dy = b.fine() ? .0015f * b.jit(1 + i) : 0.f;
        b.box(M::Wood, {0, H - t * .5f + dy, -D * .5f + pw * (i + .5f)}, {L * .5f - cleat, t * .5f, pw * .5f - gap}, 1 + i);
    }
    if (b.mid()) for (float s : {-1.f, 1.f}) {
        b.box(M::Wood, {s * (L * .5f - cleat * .5f), H - t * .5f, 0}, {cleat * .5f, t * .5f, D * .5f}, 5);
        if (b.fine()) for (int k = 0; k < 3; ++k)
            b.cyl(M::Wood, {s * (L * .5f - cleat * .5f), H - .004f, (k - 1) * D * .32f},
                  {s * (L * .5f - cleat * .5f), H + .002f, (k - 1) * D * .32f}, .011f, .011f, 6, 6);
    }
    const float tx = L * .5f - .28f;
    Frame side; side.x = {0, 0, 1}; side.y = {0, 1, 0}; side.z = {-1, 0, 0};
    for (float x : {-tx, tx}) {
        side.o = {x, 0, 0};
        // Tapered foot and bearer (side profile), angled legs, a carved lower brace.
        b.prism(M::Wood, side, {{-D * .44f, 0}, {D * .44f, 0}, {D * .40f, .05f}, {D * .3f, .075f}, {-D * .3f, .075f}, {-D * .40f, .05f}}, .045f, 11);
        b.prism(M::Wood, side, {{-D * .32f, H - t - .06f}, {D * .32f, H - t - .06f}, {D * .44f, H - t}, {-D * .44f, H - t}}, .04f, 10);
        for (float s : {-1.f, 1.f})
            b.beam(M::Wood, {x, .07f, s * D * .3f}, {x, H - t - .05f, s * D * .12f}, .035f, .03f, 12);
        if (b.fine()) b.box(M::Wood, {x, .42f, 0}, {.02f, .025f, D * .2f}, 15);
    }
    b.box(M::Wood, {0, .26f, 0}, {tx + .08f, .035f, .025f}, 13);
    if (b.fine()) for (float x : {-tx - .1f, tx + .1f}) b.box(M::Wood, {x, .26f, 0}, {.012f, .055f, .014f}, 14);
    b.socket("surface", {0, H, 0}, {0, 1, 0});
}

void bench(Builder& b) {
    const float L = b.v(1.5f, .15f), D = b.v(.30f, .1f), H = b.v(.46f, .06f), t = .055f;
    if (b.fine()) {
        // Seat with rounded ends (half-disc prisms) and a lighter worn sitting area.
        b.box(M::Wood, {0, H - t * .5f, 0}, {L * .5f - D * .5f, t * .5f, D * .5f}, 1);
        Frame top; top.o = {0, H - t * .5f, 0}; top.x = {1, 0, 0}; top.y = {0, 0, -1}; top.z = {0, 1, 0};
        for (float s : {-1.f, 1.f}) {
            Poly half;
            for (int i = 0; i <= 8; ++i) {
                const float a = -kPi * .5f + kPi * i / 8.f;
                half.push_back({s * (L * .5f - D * .5f + D * .5f * dm::cos(a)), s * D * .5f * dm::sin(a)});
            }
            b.prism(M::Wood, top, half, t * .5f - .001f, 1);
        }
        b.dye = {1.12f, 1.1f, 1.06f};
        b.box(M::Wood, {0, H + .0005f, 0}, {L * .3f, .001f, D * .3f}, 1);
        b.dye = {1, 1, 1};
        for (float sz : {-1.f, 1.f}) b.box(M::Wood, {0, H - t - .03f, sz * D * .38f}, {L * .5f - .22f, .03f, .012f}, 7);
    } else {
        b.box(M::Wood, {0, H - t * .5f, 0}, {L * .5f, t * .5f, D * .5f}, 1);
    }
    for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f}) {
        const Vec3 top{sx * (L * .5f - .16f), H - t, sz * D * .22f};
        b.turned(M::Wood, grounded({sx * (L * .5f - .06f), 0, sz * D * .45f}, top, .026f), top, legProfile(b, .029f), b.rs(2), 2);
        if (b.fine()) b.cyl(M::Wood, top, top + Vec3{0, t + .003f, 0}, .021f, .021f, b.rs(2), 3);
    }
    if (b.mid()) {
        const float rx = L * .5f - .115f;
        for (float sx : {-1.f, 1.f}) b.box(M::Wood, {sx * rx, .2f, 0}, {.02f, .02f, D * .36f}, 4);
        b.box(M::Wood, {0, .2f, 0}, {rx, .02f, .02f}, 5);
    }
    b.socket("seat_left", {-L * .25f, H, 0}, {0, 1, 0});
    b.socket("seat_right", {L * .25f, H, 0}, {0, 1, 0});
}

void stool(Builder& b) {
    const float R = b.v(.17f, .12f), H = b.v(.45f, .08f), t = .04f;
    Builder::LatheOpts caps; caps.capStart = caps.capEnd = true;
    const std::vector<Vec2> seat = b.fine()
        ? std::vector<Vec2>{{R * .9f, 0}, {R * .97f, t * .15f}, {R, t * .4f}, {R * .99f, t * .7f}, {R * .95f, t * .92f}, {R * .85f, t}}
        : std::vector<Vec2>{{R * .94f, 0}, {R, t * .45f}, {R * .97f, t}};
    b.lathe(M::Wood, at({0, H - t, 0}), seat, b.rs(), 1, caps);
    if (b.fine()) {
        // Slightly dished, worn seat centre and three wedged leg tops.
        b.dye = {1.1f, 1.08f, 1.04f};
        b.lathe(M::Wood, at({0, H, 0}), {{R * .6f, 0}, {R * .3f, .001f}}, b.rs(), 1, caps);
        b.dye = {1, 1, 1};
    }
    Vec3 foot[3], top[3];
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        top[k] = d * (R * .55f) + Vec3{0, H - t, 0};
        foot[k] = grounded(d * (R * 1.08f), top[k], .022f);
        b.turned(M::Wood, foot[k], top[k], legProfile(b, .025f), b.rs(2), 2 + k);
        if (b.fine()) b.cyl(M::Wood, top[k], top[k] + Vec3{0, t + .002f, 0}, .018f, .018f, 6, 5);
    }
    if (b.mid()) {
        const float f = .17f / (H - t);
        for (int k = 0; k < 3; ++k)
            b.turned(M::Wood, lerp(foot[k], top[k], f), lerp(foot[(k + 1) % 3], top[(k + 1) % 3], f),
                     b.fine() ? std::vector<Vec2>{{0, .011f}, {.45f, .014f}, {.5f, .016f}, {.55f, .014f}, {1, .011f}}
                              : std::vector<Vec2>{{0, .012f}, {1, .012f}}, b.rs(3), 6);
    }
    b.cylindrical = true;
    b.socket("seat", {0, H, 0}, {0, 1, 0});
}

void chair(Builder& b) {
    const float W = b.v(.46f, .08f), D = b.v(.42f, .08f), H = b.v(.45f, .05f), BH = b.v(1.f, .08f), t = .04f;
    // Seat frame rails with a woven rush seat (LOD 0) or a plank.
    if (b.fine()) {
        for (float s : {-1.f, 1.f}) {
            b.box(M::Wood, {0, H - .03f, s * (D * .5f - .03f)}, {W * .5f - .03f, .022f, .018f}, 1);
            b.box(M::Wood, {s * (W * .5f - .03f), H - .03f, 0}, {.018f, .022f, D * .5f - .03f}, 1);
        }
        const int n = 9;
        b.dye = {.78f, .72f, .58f}; // dried rush
        for (int i = 0; i < n; ++i) {
            const float fx = -W * .5f + .05f + (W - .1f) * (i + .5f) / n, fz = -D * .5f + .05f + (D - .1f) * (i + .5f) / n;
            b.box(M::Straw, {fx, H - .012f + (i % 2) * .003f, 0}, {(W - .1f) * .5f / n - .002f, .004f, D * .5f - .045f}, 20 + i);
            b.box(M::Straw, {0, H - .009f - (i % 2) * .003f, fz}, {W * .5f - .045f, .004f, (D - .1f) * .5f / n - .002f}, 40 + i);
        }
        b.dye = {1, 1, 1};
    } else {
        b.box(M::Wood, {0, H - t * .5f, 0}, {W * .5f, t * .5f, D * .5f}, 1);
    }
    for (float s : {-1.f, 1.f}) {
        if (b.fine()) b.turned(M::Wood, {s * (W * .5f - .03f), 0, D * .5f - .03f}, {s * (W * .5f - .03f), H - .01f, D * .5f - .03f}, legProfile(b, .026f), b.rs(2), 2);
        else b.box(M::Wood, {s * (W * .5f - .03f), (H - t) * .5f, D * .5f - .03f}, {.025f, (H - t) * .5f, .025f}, 2);
        b.box(M::Wood, {s * (W * .5f - .03f), BH * .5f, -D * .5f + .03f}, {.028f, BH * .5f, .028f}, 3);
        if (b.fine()) {
            Builder::LatheOpts caps; caps.capEnd = true;
            b.lathe(M::Wood, at({s * (W * .5f - .03f), BH, -D * .5f + .03f}),
                    {{.02f, 0}, {.034f, .015f}, {.024f, .03f}, {.03f, .045f}, {.006f, .07f}}, b.rs(2), 4, caps);
        }
    }
    if (b.fine()) {
        // Arched top rail, lower rail and turned spindles.
        Frame back; back.o = {0, BH - .1f, -D * .5f + .03f};
        const float half = W * .5f - .03f, rise = .06f;
        Poly arch{{-half, 0}, {half, 0}};
        for (int i = 1; i < 10; ++i) {
            const float x = half - 2.f * half * i / 10.f;
            arch.push_back({x, .05f + rise * (1.f - (x / half) * (x / half))});
        }
        b.prism(M::Wood, back, arch, .014f, 5);
        b.box(M::Wood, {0, H + .16f, -D * .5f + .03f}, {half, .025f, .014f}, 6);
        for (int i = 0; i < 4; ++i) {
            const float x = -half + 2.f * half * (i + 1) / 5.f;
            b.turned(M::Wood, {x, H + .185f, -D * .5f + .03f}, {x, BH - .1f, -D * .5f + .03f},
                     {{0, .009f}, {.15f, .013f}, {.5f, .016f}, {.85f, .013f}, {1, .009f}}, b.rs(3), 7);
        }
    } else if (b.mid()) {
        for (float y : {H + .2f, H + .36f, BH - .06f})
            b.box(M::Wood, {0, y, -D * .5f + .03f}, {W * .5f - .03f, .035f, .012f}, 5 + static_cast<unsigned>(y * 10));
    } else {
        b.box(M::Wood, {0, (H + BH) * .5f, -D * .5f + .03f}, {W * .5f - .03f, (BH - H) * .5f - .03f, .012f}, 5);
    }
    if (b.mid()) {
        b.box(M::Wood, {0, .15f, D * .5f - .03f}, {W * .5f - .03f, .015f, .015f}, 9);
        for (float s : {-1.f, 1.f}) b.box(M::Wood, {s * (W * .5f - .03f), .12f, 0}, {.015f, .015f, D * .5f - .03f}, 9);
    }
    b.socket("seat", {0, H, .02f}, {0, 0, 1});
}

void bed(Builder& b) {
    const float L = b.v(2.f, .08f), W = b.v(1.f, .12f), HH = b.v(.95f, .1f), HF = b.v(.6f, .1f);
    for (float sz : {-1.f, 1.f}) {
        if (b.fine()) {
            b.turned(M::Wood, {-L * .5f, 0, sz * W * .5f}, {-L * .5f, HH, sz * W * .5f},
                     {{0, .05f}, {.4f, .045f}, {.45f, .055f}, {.5f, .042f}, {.9f, .045f}, {.95f, .055f}, {1, .045f}}, b.rs(2), 1);
            b.turned(M::Wood, {L * .5f, 0, sz * W * .5f}, {L * .5f, HF, sz * W * .5f},
                     {{0, .05f}, {.55f, .045f}, {.6f, .055f}, {.65f, .042f}, {1, .045f}}, b.rs(2), 2);
        } else {
            b.box(M::Wood, {-L * .5f, HH * .5f, sz * W * .5f}, {.05f, HH * .5f, .05f}, 1);
            b.box(M::Wood, {L * .5f, HF * .5f, sz * W * .5f}, {.05f, HF * .5f, .05f}, 2);
        }
        b.box(M::Wood, {0, .32f, sz * W * .5f}, {L * .5f - .05f, .07f, .025f}, 3);
        if (b.fine()) for (float x : {-L * .5f, L * .5f}) {
            Builder::LatheOpts caps; caps.capEnd = true;
            b.lathe(M::Wood, at({x, x < 0 ? HH : HF, sz * W * .5f}),
                    {{.03f, 0}, {.055f, .025f}, {.05f, .045f}, {.025f, .06f}, {.03f, .075f}, {.004f, .11f}}, b.rs(2), 4, caps);
        }
    }
    for (float x : {-L * .5f, L * .5f}) b.box(M::Wood, {x, .32f, 0}, {.025f, .07f, W * .5f - .05f}, 5);
    const int boards = b.mid() ? 3 : 1;
    const float hb = (HH - .55f) / boards;
    for (int i = 0; i < boards; ++i)
        b.box(M::Wood, {-L * .5f, .45f + hb * (i + .5f), 0}, {.02f, hb * .5f - (b.fine() ? .004f : 0.f), W * .5f - .05f}, 6 + i);
    if (b.fine()) {
        // Arched cresting with a carved roundel on the headboard.
        Frame crest; crest.o = {-L * .5f, HH - .1f, 0}; crest.x = {0, 0, 1}; crest.y = {0, 1, 0}; crest.z = {-1, 0, 0};
        const float half = W * .5f - .05f;
        Poly arch{{-half, 0}, {half, 0}};
        for (int i = 1; i < 12; ++i) {
            const float x = half - 2.f * half * i / 12.f;
            arch.push_back({x, .03f + .09f * (1.f - (x / half) * (x / half))});
        }
        b.prism(M::Wood, crest, arch, .02f, 6);
        b.torus(M::Wood, rotZ({-L * .5f + .024f, HH - .2f, 0}, kPi * .5f), .07f, .012f, 16, 5, 7);
        b.stud(M::Wood, {-L * .5f + .024f, HH - .2f, 0}, {1, 0, 0}, .03f, 8);
    }
    b.box(M::Wood, {L * .5f, (.4f + HF - .04f) * .5f, 0}, {.02f, (HF - .44f) * .5f, W * .5f - .05f}, 9);
    // Straw-stuffed mattress, linen sheet, pillow and a striped wool blanket.
    b.bevel = 3.f;
    b.box(M::Cloth, {0, .43f, 0}, {L * .5f - .04f, .08f, W * .5f - .04f}, 10);
    b.box(M::Cloth, {-L * .5f + .26f, .55f, 0}, {.15f, .045f, W * .31f}, 11);
    b.bevel = 1.f;
    b.dye = {.62f, .30f, .22f}; // madder-dyed wool blanket
    b.box(M::Cloth, {.18f, .52f, 0}, {L * .5f - .26f, .012f, W * .5f - .02f}, 12);
    if (b.mid()) for (float sz : {-1.f, 1.f})
        b.box(M::Cloth, {.18f, .45f, sz * (W * .5f - .02f)}, {L * .5f - .26f, .075f, .01f}, 13);
    if (b.fine()) {
        b.dye = {.85f, .7f, .35f};
        for (float x : {-.05f, .02f, .62f, .69f}) {
            b.box(M::Cloth, {x, .5325f, 0}, {.018f, .0015f, W * .5f - .02f}, 14);
            for (float sz : {-1.f, 1.f}) b.box(M::Cloth, {x, .45f, sz * (W * .5f - .008f)}, {.018f, .075f, .0015f}, 14);
        }
        b.dye = {.95f, .93f, .86f};
        b.bevel = 2.f;
        b.box(M::Cloth, {-.36f, .535f, 0}, {.07f, .016f, W * .5f - .015f}, 15); // folded-back sheet
        b.bevel = 1.f;
    }
    b.dye = {1, 1, 1};
    b.socket("sleep", {0, .53f, 0}, {0, 1, 0});
    b.socket("head", {-L * .5f + .26f, .6f, 0}, {1, 0, 0});
}

void shelf(Builder& b) {
    const float W = b.v(.9f, .1f), H = b.v(1.6f, .1f), D = b.v(.34f, .1f), t = .025f;
    const int n = 4;
    Frame side; side.x = {0, 0, 1}; side.y = {0, 1, 0}; side.z = {-1, 0, 0};
    for (float s : {-1.f, 1.f}) {
        side.o = {s * (W * .5f - t * .5f), 0, 0};
        if (b.fine()) {
            // Shaped side: cut-out feet, sloped front top and a scrolled crest.
            b.prism(M::Wood, side, {{-D * .5f, .06f}, {D * .5f, .06f}, {D * .5f, H - .2f}, {D * .5f - .07f, H}, {-D * .5f, H}}, t * .5f, 1);
            for (float z : {-D * .5f + .04f, D * .5f - .04f})
                b.prism(M::Wood, side, {{z - .04f, 0}, {z + .04f, 0}, {z + .04f, .061f}, {z - .04f, .061f}}, t * .5f, 1);
            b.tube(M::Iron, Builder::spiral({s * (W * .5f + .002f), H - .35f, D * .5f - .02f}, {0, 0, -1}, {0, 1, 0}, .05f, .01f, 0, kTwoPi * .85f, 16), {.004f}, 5, 2);
            for (int k = 0; k < 3; ++k) b.stud(M::Wood, {s * (W * .5f), .35f + k * .4f, 0}, {s, 0, 0}, .009f, 3);
        } else {
            b.box(M::Wood, {s * (W * .5f - t * .5f), H * .5f, 0}, {t * .5f, H * .5f, D * .5f}, 1);
        }
    }
    for (int i = 0; i < n; ++i) {
        const float y = .08f + i * (H - .08f - t * .5f) / (n - 1);
        b.box(M::Wood, {0, y, 0}, {W * .5f - t, t * .5f, D * .5f - .01f}, 2 + i);
        if (b.fine() && i > 0 && i + 1 < n) b.box(M::Wood, {0, y + .018f, D * .5f - .018f}, {W * .5f - t, .008f, .006f}, 6);
        char name[16];
        std::snprintf(name, sizeof name, "shelf_%d", i);
        b.socket(name, {0, y + t * .5f, 0}, {0, 1, 0});
    }
    if (b.mid()) {
        b.box(M::Wood, {0, .035f, D * .5f - .012f}, {W * .5f - t, .035f, .01f}, 7);
        b.box(M::Wood, {0, H + .012f, .01f}, {W * .5f + .02f, .012f, D * .5f + .02f}, 10);
        b.beam(M::Wood, {-W * .5f + t, .1f, -D * .5f + .008f}, {W * .5f - t, H - .1f, -D * .5f + .008f}, .007f, .03f, 8, {0, 0, 1});
        if (b.fine())
            b.beam(M::Wood, {W * .5f - t, .1f, -D * .5f + .022f}, {-W * .5f + t, H - .1f, -D * .5f + .022f}, .007f, .03f, 9, {0, 0, 1});
    }
}

// ---------------------------------------------------------------- doors
/// Ring pull on a door face (front: +z), ring plane parallel to the face, with a round rosette.
void ringPull(Builder& b, Vec3 c, float face) {
    if (b.fine()) {
        b.cyl(M::Iron, c - Vec3{0, 0, face * .004f}, c + Vec3{0, 0, face * .006f}, .045f, .04f, 10, 40);
        b.stud(M::Iron, c + Vec3{0, 0, face * .006f}, {0, 0, face}, .014f, 40);
    } else {
        b.box(M::Iron, c, {.03f, .04f, .004f}, 40);
    }
    b.torus(M::Iron, rotX(c + Vec3{0, -.05f, face * .012f}, kPi * .5f), .045f, .006f, b.rs(), 5, 41);
}

void plankDoor(Builder& b) {
    const float W = b.v(.95f, .06f), H = b.v(2.f, .05f), lt = .045f, fw = .1f, fd = .22f;
    b.parts[0].name = "frame";
    for (float s : {-1.f, 1.f}) {
        b.box(M::Wood, {s * (W * .5f + fw * .5f), H * .5f, 0}, {fw * .5f, H * .5f, fd * .5f}, 1);
        b.collider({s * (W * .5f + fw * .5f), H * .5f, 0}, {fw * .5f, H * .5f, fd * .5f});
        if (b.fine()) {
            for (float y : {.4f, H * .5f, H - .3f}) b.box(M::Iron, {s * (W * .5f + .004f), y, -lt}, {.004f, .03f, .012f}, 4);
            b.box(M::Stone, {s * (W * .5f + fw * .5f), .06f, 0}, {fw * .5f + .02f, .06f, fd * .5f + .02f}, 5);
        }
    }
    b.box(M::Wood, {0, H + fw * .5f, 0}, {W * .5f + fw, fw * .5f, fd * .5f}, 2);
    b.collider({0, H + fw * .5f, 0}, {W * .5f + fw, fw * .5f, fd * .5f});
    if (b.fine()) b.box(M::Wood, {0, H + fw + .015f, .01f}, {W * .5f + fw + .04f, .015f, fd * .5f + .03f}, 6);
    b.box(M::Stone, {0, .012f, 0}, {W * .5f, .012f, fd * .5f}, 3);

    b.part("leaf", PropJoint::Hinge, {-W * .5f + .005f, 0, 0}, {0, 1, 0}, 0.f, 1.75f);
    const int planks = b.mid() ? 5 : 1;
    const float w = W - .01f, pw = w / planks, gap = b.fine() ? .003f : 0.f;
    for (int i = 0; i < planks; ++i) {
        const float dz = b.fine() ? .003f * b.jit(10 + i) : 0.f;
        b.box(M::Wood, {-w * .5f + pw * (i + .5f), (H + .01f) * .5f, dz}, {pw * .5f - gap, (H - .03f) * .5f, lt * .5f}, 10 + i);
    }
    b.collider({0, (H + .01f) * .5f, 0}, {w * .5f, (H - .03f) * .5f, lt * .5f + .02f});
    const float bz = -lt * .5f - .0125f, fz = lt * .5f + .004f;
    if (b.mid()) {
        for (float y : {.35f, H - .4f}) {
            b.box(M::Wood, {0, y, bz}, {w * .5f - .05f, .06f, .0125f}, 20);
            const float len = .32f * W;
            b.box(M::Iron, {-w * .5f + len, y, fz}, {len, .022f, .004f}, 21);
            if (b.fine()) {
                // Strap hinge: knuckle at the hinge edge, nails, curled terminal.
                b.cyl(M::Iron, {-w * .5f, y - .045f, 0}, {-w * .5f, y + .045f, 0}, .009f, .009f, 8, 22);
                for (int k = 0; k < 5; ++k) b.stud(M::Iron, {-w * .5f + .06f + k * len * .4f, y, fz + .004f}, {0, 0, 1}, .008f, 22);
                strapCurl(b, {-w * .5f + 2.f * len, y, 0}, 1.f, fz, .007f);
            }
        }
        ringPull(b, {w * .5f - .15f, 1.05f, lt * .5f + .004f}, 1.f);
    }
    if (b.fine()) {
        b.beam(M::Wood, {-w * .5f + .12f, .42f, bz}, {w * .5f - .12f, H - .47f, bz}, .0125f, .05f, 23, {0, 0, 1});
        ringPull(b, {w * .5f - .15f, 1.05f, -lt * .5f - .029f}, -1.f);
        // Lock plate with keyhole; a small grilled speaking window.
        b.box(M::Iron, {w * .5f - .15f, .9f, fz}, {.04f, .055f, .003f}, 24);
        b.dye = {.15f, .15f, .15f};
        b.box(M::Iron, {w * .5f - .15f, .89f, fz + .003f}, {.005f, .014f, .001f}, 25);
        b.dye = {1, 1, 1};
        for (int k = -1; k <= 1; ++k) {
            b.box(M::Iron, {k * .05f, 1.55f, fz + .004f}, {.006f, .09f, .006f}, 26);
            b.box(M::Iron, {0, 1.55f + k * .06f, fz + .01f}, {.08f, .006f, .006f}, 26);
        }
        b.box(M::Iron, {0, 1.55f, fz}, {.1f, .11f, .002f}, 27);
    }
    b.socket("handle_front", {w * .5f - .15f, 1.f, lt * .5f + .06f});
    b.socket("handle_back", {w * .5f - .15f, 1.f, -lt * .5f - .06f}, {0, 0, -1});
    b.socket("hinge", {-W * .5f, H * .5f, 0}, {0, 1, 0});
    b.socket("opening", {0, H * .5f, 0});
}

void archedDoor(Builder& b) {
    const float W = b.v(1.1f, .08f), Hs = b.v(1.75f, .06f), R = W * .5f, st = .26f, fd = .45f, lt = .06f;
    b.parts[0].name = "frame";
    // Stone jambs, block courses with alternating bond at LOD 0.
    const int courses = b.fine() ? std::max(3, static_cast<int>(Hs / .36f)) : 1;
    const float ch = Hs / courses, g = b.fine() ? .006f : 0.f;
    for (float s : {-1.f, 1.f}) {
        for (int k = 0; k < courses; ++k) {
            const float bw = (b.fine() && (k % 2)) ? st * 1.25f : st;
            const unsigned salt = static_cast<unsigned>(k * 2 + (s > 0));
            b.box(M::Stone, {s * (R + bw * .5f), ch * (k + .5f), 0}, {bw * .5f - g, ch * .5f - g, fd * .5f + .004f * b.hashUnit(salt, 3)}, salt);
        }
        b.collider({s * (R + st * .5f), Hs * .5f, 0}, {st * .5f, Hs * .5f, fd * .5f});
        if (b.fine()) {
            b.box(M::Stone, {s * (R + st * .55f), Hs + .02f, 0}, {st * .6f, .02f, fd * .5f + .025f}, 20); // impost
            b.box(M::Stone, {s * (R + st * .55f), .1f, 0}, {st * .6f, .1f, fd * .5f + .02f}, 21);         // plinth
        }
    }
    const int vous = b.fine() ? 11 : b.mid() ? 7 : 5;
    const float da = b.fine() ? .006f / R : 0.f;
    for (int k = 0; k < vous; ++k) {
        const float a0 = kPi * k / vous + da, a1 = kPi * (k + 1) / vous - da;
        const bool key = k == vous / 2;
        const float ro = R + st + (key ? .08f : 0.f);
        Poly q{{R * dm::cos(a0), R * dm::sin(a0)}, {ro * dm::cos(a0), ro * dm::sin(a0)},
               {ro * dm::cos(a1), ro * dm::sin(a1)}, {R * dm::cos(a1), R * dm::sin(a1)}};
        b.prism(M::Stone, at({0, Hs, 0}), q, fd * .5f + (key && b.fine() ? .03f : 0.f), 30 + k);
    }
    if (b.fine()) {
        // Hood moulding following the arch.
        const int n = 16;
        for (int k = 0; k < n; ++k) {
            const float a0 = kPi * k / n - (k == 0 ? .08f : 0.f), a1 = kPi * (k + 1) / n + (k == n - 1 ? .08f : 0.f);
            const float ri = R + st + .005f, ro = ri + .06f;
            Poly q{{ri * dm::cos(a0), ri * dm::sin(a0)}, {ro * dm::cos(a0), ro * dm::sin(a0)},
                   {ro * dm::cos(a1), ro * dm::sin(a1)}, {ri * dm::cos(a1), ri * dm::sin(a1)}};
            Frame hood = at({0, Hs, fd * .5f + .02f});
            b.prism(M::Stone, hood, q, .03f, 60);
        }
    }
    b.collider({0, Hs + R * .85f, 0}, {R + st, R * .15f + st * .5f, fd * .5f});
    b.box(M::Stone, {0, .012f, 0}, {R, .012f, fd * .5f}, 50);

    b.part("leaf", PropJoint::Hinge, {-R + .01f, 0, 0}, {0, 1, 0}, 0.f, 1.6f);
    const float r = R - .01f;
    Poly arch{{-r, .02f}, {r, .02f}, {r, Hs}};
    const int arc = std::max(4, b.rs());
    for (int i = 1; i < arc; ++i) {
        const float a = kPi * i / arc;
        arch.push_back({r * dm::cos(a), Hs + r * dm::sin(a)});
    }
    arch.push_back({-r, Hs});
    const int planks = b.mid() ? 5 : 1;
    const float pw = 2.f * r / planks, gap = b.fine() ? .003f : 0.f;
    for (int i = 0; i < planks; ++i)
        b.prism(M::Wood, at({0, 0, b.fine() ? .003f * b.jit(70 + i) : 0.f}), clipX(arch, -r + pw * i + gap, -r + pw * (i + 1) - gap), lt * .5f, 60 + i);
    b.collider({0, (Hs + r) * .5f, 0}, {r, (Hs + r) * .5f, lt * .5f + .02f});
    const float fz = lt * .5f + .004f;
    if (b.mid()) {
        for (float y : {.35f, 1.f, Hs - .1f}) {
            b.box(M::Iron, {-r + .8f * r, y, fz}, {.8f * r, .025f, .004f}, 70);
            if (b.fine()) {
                for (int k = 0; k < 7; ++k) b.stud(M::Iron, {-r + .08f + k * .25f * r, y, fz + .004f}, {0, 0, 1}, .011f, 71);
                strapCurl(b, {-r + 1.6f * r, y, 0}, 1.f, fz, .008f);
                b.cyl(M::Iron, {-r, y - .05f, 0}, {-r, y + .05f, 0}, .009f, .009f, 8, 72);
            }
        }
        if (b.fine()) {
            // Studded field between the straps.
            for (int row = 0; row < 4; ++row) for (int col = 0; col < 5; ++col)
                b.stud(M::Iron, {-r + pw * (col + .5f), row < 2 ? .55f + .2f * row : 1.25f + .2f * (row - 2), lt * .5f}, {0, 0, 1}, .009f, 73);
            b.stud(M::Iron, {0, Hs + r * .55f, lt * .5f}, {0, 0, 1}, .03f, 74);
            b.box(M::Iron, {r - .2f, .9f, fz}, {.045f, .06f, .003f}, 75);
        }
        ringPull(b, {r - .2f, 1.12f, lt * .5f + .004f}, 1.f);
    }
    b.socket("handle_front", {r - .2f, 1.07f, lt * .5f + .06f});
    b.socket("hinge", {-R, Hs * .5f, 0}, {0, 1, 0});
    b.socket("opening", {0, Hs * .5f, 0});
}

void trapdoor(Builder& b) {
    const float W = b.v(.9f, .1f), D = b.v(.9f, .1f), t = .07f, fw = .08f;
    b.parts[0].name = "frame";
    for (float s : {-1.f, 1.f}) {
        b.box(M::Wood, {0, t * .5f, s * (D * .5f + fw * .5f)}, {W * .5f + fw, t * .5f, fw * .5f}, 1);
        b.collider({0, t * .5f, s * (D * .5f + fw * .5f)}, {W * .5f + fw, t * .5f, fw * .5f});
        b.box(M::Wood, {s * (W * .5f + fw * .5f), t * .5f, 0}, {fw * .5f, t * .5f, D * .5f}, 2);
        b.collider({s * (W * .5f + fw * .5f), t * .5f, 0}, {fw * .5f, t * .5f, D * .5f});
        if (b.fine()) for (float k : {-1.f, 0.f, 1.f}) {
            b.stud(M::Iron, {k * W * .4f, t, s * (D * .5f + fw * .5f)}, {0, 1, 0}, .008f, 3);
            b.stud(M::Iron, {s * (W * .5f + fw * .5f), t, k * D * .4f}, {0, 1, 0}, .008f, 3);
        }
    }
    b.part("lid", PropJoint::Hinge, {0, t, -D * .5f + .005f}, {-1, 0, 0}, 0.f, 1.9f);
    const int planks = b.mid() ? 4 : 1;
    const float w = W - .01f, pw = w / planks, gap = b.fine() ? .003f : 0.f;
    for (int i = 0; i < planks; ++i)
        b.box(M::Wood, {-w * .5f + pw * (i + .5f), t - .02f + (b.fine() ? .0015f * b.jit(10 + i) : 0.f), 0},
              {pw * .5f - gap, .02f, D * .5f - .005f}, 10 + i);
    b.collider({0, t - .02f, 0}, {w * .5f, .02f, D * .5f});
    if (b.mid()) {
        for (float z : {-D * .3f, D * .3f}) b.box(M::Wood, {0, t - .0525f, z}, {w * .5f - .05f, .0125f, .04f}, 20);
        for (float x : {-W * .3f, W * .3f}) {
            b.box(M::Iron, {x, t + .003f, -D * .5f + .2f}, {.022f, .003f, .2f}, 21);
            if (b.fine()) {
                for (int k = 0; k < 4; ++k) b.stud(M::Iron, {x, t + .006f, -D * .5f + .05f + k * .1f}, {0, 1, 0}, .007f, 21);
                auto curl = Builder::spiral({x, t + .006f, -D * .5f + .43f}, {0, 0, -1}, {1, 0, 0}, .03f, .006f, 0, kTwoPi * .85f, 12);
                b.tube(M::Iron, curl, {.006f}, 5, 21);
            }
        }
        if (b.fine()) b.cyl(M::Iron, {0, t + .002f, D * .5f - .12f}, {0, t + .006f, D * .5f - .12f}, .04f, .036f, 10, 22);
        b.torus(M::Iron, at({0, t + .009f, D * .5f - .12f}), .045f, .006f, b.rs(), 5, 22);
        if (b.fine()) for (float x : {-w * .5f + .02f, w * .5f - .02f})
            b.box(M::Iron, {x, t + .002f, 0}, {.018f, .002f, D * .5f - .02f}, 23);
    }
    b.socket("handle", {0, t, D * .5f - .12f}, {0, 1, 0});
    b.socket("hinge", {0, t, -D * .5f}, {1, 0, 0});
    b.socket("opening", {0, 0, 0}, {0, -1, 0});
}

void portcullis(Builder& b) {
    const float W = b.v(2.f, .08f), H = b.v(2.6f, .06f), pw = .35f;
    b.parts[0].name = "frame";
    for (float s : {-1.f, 1.f}) {
        b.ashlar({s * (W * .5f + pw * .5f), H * .5f, 0}, {pw * .5f, H * .5f, .3f}, .32f, pw, 1 + (s > 0) * 500);
        b.collider({s * (W * .5f + pw * .5f), H * .5f, 0}, {pw * .5f, H * .5f, .3f});
        if (b.fine()) {
            // Groove the grille runs in and a guard plinth.
            b.dye = {.45f, .45f, .45f};
            b.box(M::Stone, {s * (W * .5f + .005f), H * .5f, 0}, {.006f, H * .5f, .05f}, 2);
            b.dye = {1, 1, 1};
            b.box(M::Stone, {s * (W * .5f + pw * .5f), .12f, 0}, {pw * .5f + .03f, .12f, .33f}, 3);
        }
    }
    // Gatehouse headwall: as tall as the travel, so the raised grille disappears into it.
    const float wall = H - .2f;
    b.ashlar({0, H + wall * .5f, 0}, {W * .5f + pw, wall * .5f, .3f}, .3f, .55f, 1000);
    b.collider({0, H + wall * .5f, 0}, {W * .5f + pw, wall * .5f, .3f});
    if (b.mid()) b.box(M::Stone, {0, H + .06f, .31f}, {W * .5f + pw, .06f, .02f}, 4);
    if (b.fine()) {
        // Corbelled string course and machicolation-like corbels near the top.
        b.box(M::Stone, {0, H + wall - .1f, .33f}, {W * .5f + pw + .02f, .05f, .04f}, 5);
        for (int k = 0; k < 7; ++k)
            b.box(M::Stone, {-W * .5f - pw + .2f + k * (W + 2.f * pw - .4f) / 6.f, H + wall - .2f, .33f}, {.06f, .05f, .035f}, 6);
    }

    b.part("grille", PropJoint::Slide, {0, 0, 0}, {0, 1, 0}, 0.f, H - .3f);
    const int n = b.detail == 2 ? 5 : 7;
    for (int i = 0; i < n; ++i) {
        const float x = -W * .5f + .12f + i * (W - .24f) / (n - 1);
        b.box(M::Wood, {x, (.12f + H + .1f) * .5f, 0}, {.035f, (H + .1f - .12f) * .5f, .035f}, 10 + i);
        if (b.fine()) {
            b.cyl(M::Iron, {x, .16f, 0}, {x, 0, 0}, .045f, .003f, 4, 30);
            b.box(M::Iron, {x, .19f, 0}, {.039f, .03f, .039f}, 30);
        } else {
            b.cyl(M::Iron, {x, .14f, 0}, {x, 0, 0}, .04f, .004f, b.rs(2), 30);
        }
    }
    const int m = b.detail == 2 ? 3 : 5;
    for (int j = 0; j < m; ++j) {
        const float y = .35f + j * (H - .5f) / (m - 1);
        b.box(M::Wood, {0, y, .06f}, {W * .5f - .06f, .03f, .025f}, 20 + j);
        if (b.fine()) {
            b.box(M::Wood, {0, y, -.06f}, {W * .5f - .06f, .03f, .025f}, 25 + j);
            for (int i = 0; i < n; ++i) {
                const float x = -W * .5f + .12f + i * (W - .24f) / (n - 1);
                b.box(M::Iron, {x, y, .0f}, {.042f, .036f, .088f}, 31);
                b.stud(M::Iron, {x, y, .088f}, {0, 0, 1}, .014f, 31);
            }
        }
    }
    b.collider({0, (H + .1f) * .5f, .02f}, {W * .5f, (H + .1f) * .5f, .07f});
    b.socket("winch", {0, H + wall, 0}, {0, 1, 0});
    b.socket("opening", {0, H * .5f, 0});
}

// ---------------------------------------------------------------- tools (lying along +X)
void hammer(Builder& b) {
    const float Lh = b.v(.34f, .1f), hz = b.v(.065f, .12f), hy = .025f;
    if (b.fine()) {
        b.turned(M::Wood, {-Lh * .5f, hy, 0}, {Lh * .5f, hy, 0},
                 {{0, .015f}, {.04f, .018f}, {.25f, .017f}, {.6f, .013f}, {.9f, .014f}, {1, .015f}}, b.rs(2), 1);
        for (int k = 0; k < 5; ++k) // leather grip binding
            b.torus(M::Leather, rotZ({-Lh * .42f + k * .018f, hy, 0}, kPi * .5f), .0175f, .003f, 10, 4, 6);
    } else {
        b.cyl(M::Wood, {-Lh * .5f, hy, 0}, {Lh * .5f, hy, 0}, .017f, .015f, b.rs(2), 1);
    }
    b.box(M::Iron, {Lh * .5f, hy, hz * .2f}, {.024f, hy, hz * .8f}, 2);
    if (b.mid()) {
        b.turned(M::Iron, {Lh * .5f, hy, hz}, {Lh * .5f, hy, hz + .016f}, {{0, .02f}, {.4f, .024f}, {1, .022f}}, b.rs(2), 3);
        if (b.fine()) {
            // Split claw curving back.
            for (float s : {-1.f, 1.f}) {
                std::vector<Vec3> pts;
                for (int i = 0; i <= 6; ++i) {
                    const float t = i / 6.f;
                    pts.push_back({Lh * .5f + s * .01f, hy - .004f * t - .006f * t * t, -hz * .6f - .06f * t});
                }
                b.tube(M::Iron, pts, {.011f, .01f, .009f, .008f, .006f, .004f, .002f}, 6, 4);
            }
        } else {
            b.box(M::Iron, {Lh * .5f, hy, -hz * .6f - .015f}, {.017f, .01f, .015f}, 4);
        }
    }
    if (b.fine()) b.box(M::Wood, {Lh * .5f, hy * 2.f + .002f, hz * .2f}, {.01f, .002f, .012f}, 5);
    b.socket("grip", {-Lh * .3f, hy, 0}, {1, 0, 0});
    b.socket("strike", {Lh * .5f, hy, hz + .016f});
}

void axe(Builder& b) {
    const float Lh = b.v(.75f, .1f), r = .018f, y = r * 1.3f;
    const float hx = Lh * .5f - .035f;
    if (b.fine()) {
        // Curved haft with a swelled butt.
        std::vector<Vec3> pts;
        std::vector<float> radii;
        for (int i = 0; i <= 12; ++i) {
            const float t = i / 12.f;
            pts.push_back({-Lh * .5f + Lh * t, y, .02f * dm::sin(kPi * t * 1.3f) - .01f * t});
            radii.push_back(r * (t < .08f ? 1.25f - t * 2.f : .95f + .1f * t));
        }
        b.tube(M::Wood, pts, radii, b.rs(2), 1);
        for (int k = 0; k < 6; ++k)
            b.torus(M::Leather, rotZ({-Lh * .38f + k * .022f, y, .02f * dm::sin(kPi * (.12f + k * .03f) * 1.3f)}, kPi * .5f), r * 1.02f, .0035f, 10, 4, 2);
    } else {
        b.cyl(M::Wood, {-Lh * .5f, y, 0}, {Lh * .5f, y, 0}, r * 1.05f, r * .95f, b.rs(2), 1);
    }
    b.box(M::Iron, {hx, y, 0}, {.035f, y, .028f}, 3);
    Frame f; f.o = {hx, .008f, .02f}; f.x = {1, 0, 0}; f.y = {0, 0, 1}; f.z = {0, -1, 0};
    if (b.fine()) {
        // Bearded blade: narrow neck, flaring cheek, bright honed edge.
        b.prism(M::Iron, f, {{-.022f, 0}, {.022f, 0}, {.03f, .07f}, {-.03f, .07f}}, .008f, 4);
        b.prism(M::Iron, f, {{-.03f, .07f}, {.03f, .07f}, {.08f, .15f}, {.05f, .175f}, {-.09f, .17f}, {-.07f, .12f}}, .006f, 4);
        b.dye = {1.9f, 1.9f, 1.85f};
        b.prism(M::Iron, f, {{.05f, .172f}, {.08f, .147f}, {.088f, .156f}, {.055f, .182f}}, .003f, 5);
        b.prism(M::Iron, f, {{-.09f, .165f}, {.05f, .172f}, {.055f, .182f}, {-.09f, .178f}}, .003f, 5);
        b.dye = {1, 1, 1};
    } else {
        b.prism(M::Iron, f, {{-.022f, 0}, {.022f, 0}, {.07f, .15f}, {0, .17f}, {-.06f, .15f}}, .007f, 4);
    }
    if (b.mid()) b.box(M::Iron, {hx, y, -.04f}, {.025f, y * .9f, .014f}, 5);
    b.socket("grip", {-Lh * .3f, y, 0}, {1, 0, 0});
    b.socket("edge", {hx, .008f, .19f});
}

void pitchfork(Builder& b) {
    const float Lh = b.v(1.4f, .08f), r = .017f, y = r * 1.25f;
    b.cyl(M::Wood, {-Lh * .5f, y, 0}, {Lh * .5f - .04f, y, 0}, r, r, b.rs(2), 1);
    if (b.mid()) b.turned(M::Iron, {Lh * .5f - .12f, y, 0}, {Lh * .5f + .03f, y, 0},
                          {{0, y * .9f}, {.15f, y}, {.85f, y}, {1, y * .8f}}, b.rs(2), 2);
    if (b.fine()) {
        // Forged tines: curved, tapering, from a bowed crossbar.
        std::vector<Vec3> bar;
        for (int i = 0; i <= 8; ++i) {
            const float z = -.11f + .22f * i / 8.f;
            bar.push_back({Lh * .5f + .03f + .025f * (z / .11f) * (z / .11f), y, z});
        }
        b.tube(M::Iron, bar, {.009f}, 6, 3);
        for (float z0 : {-.11f, 0.f, .11f}) {
            std::vector<Vec3> pts;
            std::vector<float> radii;
            const float x0 = Lh * .5f + .03f + .025f * (z0 / .11f) * (z0 / .11f);
            for (int i = 0; i <= 8; ++i) {
                const float t = i / 8.f;
                pts.push_back({x0 + .32f * t, y + .03f * t * t, z0 * (1.f - .25f * t)});
                radii.push_back(.009f * (1.f - .85f * t));
            }
            b.tube(M::Iron, pts, radii, 6, 4);
        }
        b.box(M::Iron, {Lh * .5f - .2f, y, 0}, {.004f, y * .99f, y * .99f}, 5);
    } else {
        b.box(M::Iron, {Lh * .5f + .03f, y, 0}, {.015f, .012f, .1f}, 3);
        for (float z : {-.09f, 0.f, .09f})
            b.cyl(M::Iron, {Lh * .5f + .03f, y, z}, {Lh * .5f + .34f, y + .006f, z}, .009f, .002f, b.rs(3), 4);
    }
    b.socket("grip", {-Lh * .2f, y, 0}, {1, 0, 0});
    b.socket("tip", {Lh * .5f + .34f, y, 0}, {1, 0, 0});
}

void shovel(Builder& b) {
    const float Lh = b.v(.95f, .08f), r = .0198f;
    b.cyl(M::Wood, {-Lh * .5f, r, 0}, {Lh * .5f, r, 0}, r / 1.1f, r, b.rs(2), 1);
    if (b.fine()) {
        // Turned T-grip, wooden blade with rounded shoulders and an iron shoe.
        b.turned(M::Wood, {-Lh * .5f - .02f, r, -.075f}, {-Lh * .5f - .02f, r, .075f},
                 {{0, .014f}, {.1f, .018f}, {.5f, .016f}, {.9f, .018f}, {1, .014f}}, b.rs(2), 2);
        Frame f; f.o = {Lh * .5f, .012f, 0}; f.x = {1, 0, 0}; f.y = {0, 0, 1}; f.z = {0, -1, 0};
        Poly blade{{-.02f, -.03f}, {-.02f, .03f}, {0.f, .07f}, {.03f, .1f}, {.08f, .115f}, {.28f, .115f}, {.28f, -.115f},
                   {.08f, -.115f}, {.03f, -.1f}, {0.f, -.07f}};
        std::reverse(blade.begin(), blade.end());
        b.prism(M::Wood, f, blade, .012f, 3);
        b.box(M::Iron, {Lh * .5f + .29f, .013f, 0}, {.022f, .013f, .118f}, 4);
        for (float s : {-1.f, 1.f}) b.box(M::Iron, {Lh * .5f + .2f, .013f, s * .114f}, {.09f, .013f, .006f}, 5);
        for (int k = -2; k <= 2; ++k) b.stud(M::Iron, {Lh * .5f + .27f, .026f, k * .045f}, {0, 1, 0}, .005f, 6);
    } else {
        b.cyl(M::Wood, {-Lh * .5f - .02f, r, -.07f}, {-Lh * .5f - .02f, r, .07f}, .016f, .016f, b.rs(2), 2);
        b.box(M::Wood, {Lh * .5f + .14f, .012f, 0}, {.15f, .012f, .115f}, 3);
        if (b.mid()) b.box(M::Iron, {Lh * .5f + .29f, .013f, 0}, {.02f, .013f, .12f}, 4);
    }
    b.socket("grip", {-Lh * .5f - .02f, r, 0}, {1, 0, 0});
    b.socket("edge", {Lh * .5f + .31f, .012f, 0}, {1, 0, 0});
}

void anvil(Builder& b) {
    const float Hs = b.v(.5f, .1f);
    Builder::LatheOpts bark; bark.capStart = true; bark.wobble = .05f; bark.folds = b.fine() ? .025f : 0.f;
    const std::vector<Vec2> stump = b.fine()
        ? std::vector<Vec2>{{.29f, 0}, {.27f, .03f}, {.25f, .08f}, {.245f, .2f}, {.24f, .35f}, {.24f, Hs}}
        : std::vector<Vec2>{{.27f, 0}, {.25f, .06f}, {.24f, Hs}};
    b.dye = {.72f, .64f, .56f}; // weathered bark
    b.lathe(M::Wood, at({}), stump, b.rs(), 1, bark);
    // End grain: lighter heartwood rings on the top.
    Builder::LatheOpts top; top.capEnd = true; top.wobble = .05f;
    b.dye = {1.25f, 1.15f, 1.f};
    b.lathe(M::Wood, at({}), {{.24f, Hs}, {.235f, Hs}}, b.rs(), 1, top);
    if (b.fine()) for (int k = 1; k <= 3; ++k) {
        b.dye = k % 2 ? Vec3{1.05f, .98f, .9f} : Vec3{1.3f, 1.2f, 1.05f};
        Builder::LatheOpts ring; ring.capEnd = true; ring.wobble = .05f;
        b.lathe(M::Wood, at({}), {{.24f - .055f * k, Hs + .0005f * k}, {.235f - .055f * k, Hs + .0005f * k}}, b.rs(), 1, ring);
    }
    b.dye = {1, 1, 1};
    if (b.mid()) {
        Builder::LatheOpts band; band.wobble = .05f;
        b.lathe(M::Iron, at({}), {{.247f, .1f}, {.26f, .105f}, {.26f, .135f}, {.247f, .14f}}, b.rs(), 2, band);
    }
    const float y0 = Hs;
    if (b.fine()) {
        // Feet, hourglass waist, chamfered face, curved horn, step and hardy/pritchel holes.
        for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
            b.box(M::Iron, {sx * .12f, y0 + .02f, sz * .085f}, {.05f, .02f, .04f}, 3);
        const Frame waist = at({0, y0 + .04f, 0});
        b.prism(M::Iron, waist, {{-.17f, 0}, {.17f, 0}, {.09f, .07f}, {-.09f, .07f}}, .06f, 3);
        b.prism(M::Iron, waist, {{-.09f, .07f}, {.09f, .07f}, {.17f, .13f}, {-.17f, .13f}}, .055f, 3);
        b.box(M::Iron, {0, y0 + .21f, 0}, {.2f, .05f, .075f}, 3);
        b.dye = {1.5f, 1.5f, 1.5f};
        b.box(M::Iron, {-.02f, y0 + .262f, 0}, {.17f, .002f, .07f}, 3);
        b.dye = {1, 1, 1};
        b.box(M::Iron, {.22f, y0 + .2f, 0}, {.03f, .04f, .06f}, 3);
        std::vector<Vec3> horn;
        std::vector<float> radii;
        for (int i = 0; i <= 10; ++i) {
            const float t = i / 10.f;
            horn.push_back({.24f + .2f * t, y0 + .225f + .02f * t - .03f * t * t, 0});
            radii.push_back(.05f * (1.f - t) + .004f);
        }
        b.tube(M::Iron, horn, radii, b.rs(), 4);
        b.box(M::Iron, {-.24f, y0 + .23f, 0}, {.05f, .03f, .055f}, 5);
        b.dye = {.15f, .15f, .15f};
        b.box(M::Iron, {-.15f, y0 + .263f, 0}, {.013f, .001f, .013f}, 6);
        b.box(M::Iron, {-.09f, y0 + .263f, .03f}, {.006f, .001f, .006f}, 6);
        b.dye = {1, 1, 1};
        for (int k = 0; k < 4; ++k) {
            const float a = kTwoPi * k / 4.f + .4f;
            b.stud(M::Iron, {.26f * dm::cos(a), .12f, .26f * dm::sin(a)}, {dm::cos(a), 0, dm::sin(a)}, .008f, 7);
        }
    } else {
        b.box(M::Iron, {0, y0 + .04f, 0}, {.16f, .04f, .12f}, 3);
        b.box(M::Iron, {0, y0 + .12f, 0}, {.09f, .04f, .07f}, 3);
        b.box(M::Iron, {0, y0 + .21f, 0}, {.2f, .05f, .075f}, 3);
        b.cyl(M::Iron, {.2f, y0 + .22f, 0}, {.42f, y0 + .24f, 0}, .055f, .008f, b.rs(), 4);
        if (b.mid()) b.box(M::Iron, {-.24f, y0 + .225f, 0}, {.04f, .035f, .06f}, 5);
    }
    b.socket("work_surface", {0, y0 + .26f, 0}, {0, 1, 0});
    b.socket("horn", {.44f, y0 + .22f, 0}, {1, 0, 0});
}

// ---------------------------------------------------------------- containers
void barrel(Builder& b) {
    const float H = b.v(.9f, .08f), r0 = b.v(.27f, .08f), rb = r0 * 1.22f, ri = r0 - .015f;
    auto radius = [&](float y) { return r0 + (rb - r0) * dm::sin(kPi * y / H); };
    const int rows = b.fine() ? 10 : b.mid() ? 6 : 4;
    std::vector<Vec2> outer;
    for (int i = 0; i <= rows; ++i) { const float y = H * i / rows; outer.push_back({radius(y), y}); }
    if (b.mid()) {
        std::vector<Vec2> path{{ri, .03f}, {ri, 0}};
        path.insert(path.end(), outer.begin(), outer.end());
        path.push_back({ri, H}); path.push_back({ri, H - .03f});
        if (b.fine()) {
            const int staves = 18;
            for (int k = 0; k < staves; ++k) {
                Builder::LatheOpts o; o.a0 = kTwoPi * k / staves + .004f; o.a1 = kTwoPi * (k + 1) / staves - .004f;
                o.scale = 1.f + .004f * b.jit(300 + k);
                b.lathe(M::Wood, at({}), path, 3, 1 + k, o);
            }
            b.dye = {.35f, .3f, .27f}; // dark seams between the staves
            Builder::LatheOpts in; in.scale = .992f;
            b.lathe(M::Wood, at({}), outer, 18, 0, in);
            b.dye = {1, 1, 1};
        } else {
            b.lathe(M::Wood, at({}), path, b.rs(), 1);
        }
        if (b.fine()) {
            // Head boards and a wooden bung.
            const float hy = H - .03f;
            Frame top; top.o = {0, hy, 0}; top.x = {1, 0, 0}; top.y = {0, 0, -1}; top.z = {0, 1, 0};
            for (int k = 0; k < 3; ++k) {
                const float z0 = -ri + 2.f * ri * k / 3.f + .003f, z1 = -ri + 2.f * ri * (k + 1) / 3.f - .003f;
                Poly board; // circle slice in (x, -z), counter-clockwise
                for (int i = 6; i >= 0; --i) {
                    const float z = z0 + (z1 - z0) * i / 6.f;
                    board.push_back({std::sqrt(std::max(0.f, ri * ri - z * z)) - .002f, -z});
                }
                for (int i = 0; i <= 6; ++i) {
                    const float z = z0 + (z1 - z0) * i / 6.f;
                    board.push_back({-std::sqrt(std::max(0.f, ri * ri - z * z)) + .002f, -z});
                }
                b.prism(M::Wood, top, board, .006f, 200 + k);
            }
            b.cyl(M::Wood, {0, .03f, 0}, {0, hy - .006f, 0}, ri, ri, b.rs(), 20);
            b.turned(M::Wood, {0, H * .5f, rb - .012f}, {0, H * .5f, rb + .015f}, {{0, .026f}, {.5f, .028f}, {.8f, .024f}, {1, .02f}}, 8, 22);
            b.turned(M::Wood, {0, .1f, radius(.1f) - .01f}, {0, .1f, radius(.1f) + .05f}, {{0, .016f}, {.5f, .014f}, {.8f, .02f}, {1, .02f}}, 8, 23);
        } else {
            b.cyl(M::Wood, {0, .03f, 0}, {0, H - .03f, 0}, ri, ri, b.rs(), 20);
        }
    } else {
        Builder::LatheOpts caps; caps.capStart = caps.capEnd = true;
        b.lathe(M::Wood, at({}), outer, b.rs(), 1, caps);
    }
    std::vector<float> hoops = b.mid() ? std::vector<float>{.05f, H * .27f, H * .73f, H - .05f}
                                       : std::vector<float>{H * .27f, H * .73f};
    for (float y : hoops) {
        const float y0 = y - .018f, y1 = y + .018f, rr = std::max(radius(y0), radius(y1)) + .001f;
        b.lathe(M::Iron, at({}), {{rr, y0}, {rr + .006f, y0 + .004f}, {rr + .006f, y1 - .004f}, {rr, y1}}, b.rs(), 21);
        if (b.fine()) for (int k = 0; k < 3; ++k) {
            const float a = kTwoPi * k / 3.f + y * 7.f;
            b.stud(M::Iron, {(rr + .006f) * dm::cos(a), y, (rr + .006f) * dm::sin(a)}, {dm::cos(a), 0, dm::sin(a)}, .005f, 21);
        }
    }
    b.cylindrical = true;
    b.socket("top", {0, H, 0}, {0, 1, 0});
    b.socket("tap", {0, .1f, radius(.1f) + .05f});
}

void chest(Builder& b) {
    const float W = b.v(.9f, .1f), D = b.v(.5f, .1f), Hb = b.v(.42f, .08f);
    const float y0 = b.mid() ? .03f : 0.f;
    const int planks = b.fine() ? 3 : 1;
    const float ph = (Hb - y0) / planks, gap = b.fine() ? .002f : 0.f;
    for (int i = 0; i < planks; ++i)
        b.box(M::Wood, {0, y0 + ph * (i + .5f), b.fine() ? .002f * b.jit(400 + i) : 0.f}, {W * .5f, ph * .5f - gap, D * .5f}, 1 + i);
    const float fz = D * .5f + .004f;
    if (b.mid()) {
        for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
            b.box(M::Wood, {sx * (W * .5f - .045f), .015f, sz * (D * .5f - .045f)}, {.045f, .015f, .045f}, 5);
        for (float x : {-W * .3f, W * .3f}) for (float s : {-1.f, 1.f}) {
            b.box(M::Iron, {x, (Hb + y0) * .5f, s * fz}, {.025f, (Hb - y0) * .5f, .004f}, 6);
            if (b.fine()) for (int k = 0; k < 4; ++k)
                b.stud(M::Iron, {x, y0 + .05f + k * (Hb - y0 - .1f) / 3.f, s * (fz + .004f)}, {0, 0, s}, .008f, 6);
        }
        b.box(M::Iron, {0, Hb - .07f, D * .5f + .006f}, {.05f, .06f, .006f}, 7);
    }
    if (b.fine()) {
        b.dye = {.15f, .15f, .15f};
        b.box(M::Iron, {0, Hb - .09f, D * .5f + .0125f}, {.005f, .012f, .001f}, 8);
        b.dye = {1, 1, 1};
        for (float s : {-1.f, 1.f}) {
            b.box(M::Iron, {s * (W * .5f + .004f), Hb - .1f, 0}, {.004f, .025f, .04f}, 9);
            b.torus(M::Iron, rotZ({s * (W * .5f + .012f), Hb - .15f, 0}, -kPi * .5f), .04f, .006f, b.rs(), 5, 9);
            // L-shaped corner irons with nails, front and back.
            for (float sz : {-1.f, 1.f}) {
                const float cz = sz * (D * .5f + .004f);
                b.box(M::Iron, {s * (W * .5f - .05f), y0 + .045f, cz}, {.05f, .015f, .004f}, 10);
                b.box(M::Iron, {s * (W * .5f - .015f), y0 + .09f, cz}, {.015f, .06f, .004f}, 10);
                b.box(M::Iron, {s * (W * .5f - .05f), Hb - .03f, cz}, {.05f, .015f, .004f}, 10);
                b.stud(M::Iron, {s * (W * .5f - .07f), y0 + .045f, cz + sz * .004f}, {0, 0, sz}, .007f, 10);
                b.stud(M::Iron, {s * (W * .5f - .015f), y0 + .12f, cz + sz * .004f}, {0, 0, sz}, .007f, 10);
            }
        }
    }
    b.part("lid", PropJoint::Hinge, {0, Hb, -D * .5f}, {-1, 0, 0}, 0.f, 1.95f);
    b.box(M::Wood, {0, Hb + .02f, 0}, {W * .5f + .01f, .02f, D * .5f + .01f}, 11);
    const float th = .8f, half = D * .5f + .01f, Rr = half / dm::sin(th), yc = -Rr * dm::cos(th);
    auto segment = [&](float rad, int n) {
        Poly poly;
        for (int k = 0; k <= n; ++k) {
            const float a = kPi * .5f - th + 2.f * th * k / n;
            poly.push_back({rad * dm::cos(a), yc + rad * dm::sin(a)});
        }
        return poly;
    };
    Frame lf; lf.o = {0, Hb + .04f, 0}; lf.x = {0, 0, 1}; lf.y = {0, 1, 0}; lf.z = {-1, 0, 0};
    const int na = b.fine() ? 14 : b.mid() ? 6 : 3;
    b.prism(M::Wood, lf, segment(Rr, na), W * .5f + .01f, 12);
    if (b.mid()) {
        for (float x : {-W * .3f, W * .3f}) {
            Frame sf = lf; sf.o.x = x;
            b.prism(M::Iron, sf, segment(Rr + .006f, na), .025f, 13);
            if (b.fine()) for (int k = 1; k < na; k += 2) {
                const float a = kPi * .5f - th + 2.f * th * k / na;
                const Vec3 n{0, dm::sin(a), dm::cos(a)};
                b.stud(M::Iron, {x, Hb + .04f + yc + (Rr + .006f) * dm::sin(a), (Rr + .006f) * dm::cos(a)}, n, .008f, 13);
            }
        }
        b.box(M::Iron, {0, Hb - .01f, D * .5f + .012f}, {.02f, .05f, .004f}, 14);
    }
    if (b.fine()) {
        // Hanging padlock on the hasp.
        b.box(M::Iron, {0, Hb - .1f, D * .5f + .03f}, {.03f, .028f, .01f}, 15);
        b.torus(M::Iron, rotX({0, Hb - .07f, D * .5f + .03f}, kPi * .5f), .02f, .004f, 10, 4, 15, kPi, kTwoPi);
        for (float x : {-W * .5f - .01f, W * .5f + .01f}) {
            Frame ef = lf; ef.o.x = x - (x > 0 ? .004f : -.004f);
            b.prism(M::Iron, ef, segment(Rr + .004f, na), .004f, 16);
        }
    }
    b.socket("interaction", {0, Hb * .7f, D * .5f + .1f});
    b.socket("lock", {0, Hb - .07f, D * .5f + .012f});
    b.socket("contents", {0, .1f, 0}, {0, 1, 0});
}

void crate(Builder& b) {
    const float S = b.v(.6f, .12f), W = S, D = S, H = S * b.v(.9f, .08f);
    if (b.detail == 2) {
        b.box(M::Wood, {0, H * .5f, 0}, {W * .5f, H * .5f, D * .5f}, 1);
    } else {
        b.dye = {.6f, .58f, .56f};
        b.box(M::Wood, {0, H * .5f, 0}, {W * .5f - .015f, H * .5f - .015f, D * .5f - .015f}, 1);
        b.dye = {1, 1, 1};
        for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
            b.box(M::Wood, {sx * (W * .5f - .02f), H * .5f, sz * (D * .5f - .02f)}, {.02f, H * .5f, .02f}, 2);
        for (float y : {.02f, H - .02f}) for (float s : {-1.f, 1.f}) {
            b.box(M::Wood, {0, y, s * (D * .5f - .02f)}, {W * .5f - .04f, .02f, .02f}, 3);
            b.box(M::Wood, {s * (W * .5f - .02f), y, 0}, {.02f, .02f, D * .5f - .04f}, 4);
        }
    }
    if (b.fine()) {
        const float ph = (H - .08f) / 3.f, pd = (D - .08f) / 3.f;
        for (int i = 0; i < 3; ++i) for (float s : {-1.f, 1.f}) {
            const float y = .04f + ph * (i + .5f);
            b.box(M::Wood, {0, y, s * (D * .5f - .012f)}, {W * .5f - .04f, ph * .5f - .004f, .008f}, 10 + i);
            b.box(M::Wood, {s * (W * .5f - .012f), y, 0}, {.008f, ph * .5f - .004f, D * .5f - .04f}, 13 + i);
            if (i != 1 || s < 0)
                b.box(M::Wood, {0, H - .012f, -D * .5f + .04f + pd * (i + .5f)}, {W * .5f - .04f, .008f, pd * .5f - .004f}, 16 + i);
        }
        for (float s : {-1.f, 1.f}) {
            b.beam(M::Wood, {-W * .5f + .04f, .04f, s * (D * .5f - .006f)}, {W * .5f - .04f, H - .04f, s * (D * .5f - .006f)},
                   .006f, .03f, 20, {0, 0, 1});
            // Rope handles through the side boards.
            std::vector<Vec3> rope;
            for (int i = 0; i <= 10; ++i) {
                const float a = kPi * i / 10.f;
                rope.push_back({s * (W * .5f + .008f + .025f * dm::sin(a)), H * .62f - .05f * dm::sin(a) * .4f, -.08f + .16f * i / 10.f});
            }
            b.tube(M::Rope, rope, {.009f}, 6, 21);
            for (float z : {-.08f, .08f}) b.stud(M::Rope, {s * (W * .5f + .004f), H * .62f, z}, {s, 0, 0}, .014f, 21);
        }
        // Nail heads at the batten crossings, straw spilling from the open board.
        for (float sx : {-1.f, 1.f}) for (float y : {.02f, H - .02f})
            for (float sz : {-1.f, 1.f}) b.stud(M::Iron, {sx * (W * .5f - .02f), y, sz * D * .5f}, {0, 0, sz}, .006f, 22);
        for (int k = 0; k < 14; ++k) {
            const float x = ((k + .5f) / 14.f - .5f) * (W - .14f) + .02f * b.jit(500 + k, 1);
            const float a = kTwoPi * k * .382f + 1.5f * b.jit(500 + k, 2);
            const float tilt = .55f + .25f * b.jit(500 + k, 3);
            b.beam(M::Straw, {x, H - .03f, -D * .5f + .04f + pd * 1.5f}, {x + .05f * dm::cos(a), H + .04f * tilt + .01f, -D * .5f + .04f + pd * 1.5f + .05f * dm::sin(a)},
                   .002f, .002f, 23);
        }
    }
    b.socket("top", {0, H, 0}, {0, 1, 0});
}

void bucket(Builder& b) {
    const float H = b.v(.32f, .08f), rb = b.v(.13f, .08f), rt = rb * 1.22f;
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    const std::vector<Vec2> wall{{rb, 0}, {rt, H}, {rt - .012f, H}, {rb - .012f, .025f}};
    if (b.fine()) {
        const int staves = 14;
        for (int k = 0; k < staves; ++k) {
            Builder::LatheOpts s; s.a0 = kTwoPi * k / staves + .006f; s.a1 = kTwoPi * (k + 1) / staves - .006f;
            s.scale = 1.f + .006f * b.jit(600 + k);
            b.lathe(M::Wood, at({}), wall, 3, 1 + k, s);
        }
        b.dye = {.35f, .3f, .27f};
        Builder::LatheOpts in; in.capStart = in.capEnd = true; in.scale = .985f;
        b.lathe(M::Wood, at({}), wall, 14, 0, in);
        b.dye = {.55f, .65f, .72f}; // a little water
        Builder::LatheOpts water; water.capEnd = true;
        b.lathe(M::Wood, at({}), {{rb - .012f + (rt - rb) * .55f, H * .55f}, {rb - .016f + (rt - rb) * .55f, H * .55f}}, 14, 0, water);
        b.dye = {1, 1, 1};
    } else {
        b.lathe(M::Wood, at({}), wall, b.rs(), 1, o);
    }
    std::vector<float> hoops = b.mid() ? std::vector<float>{.045f, H - .06f} : std::vector<float>{H - .06f};
    for (float y : hoops) {
        const float rr = rb + (rt - rb) * (y + .015f) / H + .001f;
        b.lathe(M::Iron, at({}), {{rr - .003f, y - .015f}, {rr + .004f, y - .012f}, {rr + .004f, y + .012f}, {rr, y + .015f}}, b.rs(), 2);
    }
    if (b.fine()) {
        // Bail with a turned wooden grip, riveted ears.
        std::vector<Vec3> bail;
        for (int i = 0; i <= 16; ++i) {
            const float a = kPi * i / 16.f;
            bail.push_back({(rt + .014f) * dm::cos(a), H - .035f + (rt + .014f) * .9f * dm::sin(a), 0});
        }
        b.tube(M::Iron, bail, {.005f}, 6, 3);
        b.turned(M::Wood, {-.05f, H - .035f + (rt + .014f) * .9f, 0}, {.05f, H - .035f + (rt + .014f) * .9f, 0},
                 {{0, .011f}, {.2f, .014f}, {.8f, .014f}, {1, .011f}}, 8, 5);
        for (float s : {-1.f, 1.f}) {
            b.box(M::Iron, {s * (rt + .002f), H - .045f, 0}, {.006f, .03f, .014f}, 4);
            b.stud(M::Iron, {s * (rt + .008f), H - .06f, 0}, {s, 0, 0}, .005f, 4);
        }
    } else if (b.mid()) {
        b.torus(M::Iron, rotX({0, H - .03f, 0}, kPi * .5f), rt + .012f, .005f, b.rs(), 5, 3, kPi, kTwoPi);
    }
    b.cylindrical = true;
    b.socket("handle", {0, H + rt - .02f, 0}, {0, 1, 0});
    b.socket("fill", {0, H - .02f, 0}, {0, 1, 0});
}

void sack(Builder& b) {
    const float H = b.v(.62f, .1f), R = b.v(.22f, .1f);
    std::vector<Vec2> body = b.detail == 2
        ? std::vector<Vec2>{{R * .82f, 0}, {R, H * .3f}, {R * .7f, H * .8f}, {R * .2f, H * .93f}}
        : b.fine() ? std::vector<Vec2>{{R * .8f, 0}, {R * .93f, .025f}, {R * .99f, .07f}, {R, H * .2f}, {R * 1.01f, H * .35f},
                                       {R * .97f, H * .5f}, {R * .9f, H * .63f}, {R * .76f, H * .74f}, {R * .55f, H * .83f},
                                       {R * .32f, H * .89f}, {R * .2f, H * .93f}}
                   : std::vector<Vec2>{{R * .82f, 0}, {R * .98f, .07f}, {R, H * .3f}, {R * .95f, H * .6f},
                                       {R * .7f, H * .8f}, {R * .3f, H * .9f}, {R * .2f, H * .93f}};
    b.dye = {.82f, .72f, .52f}; // undyed burlap
    Builder::LatheOpts o; o.capStart = true; o.wobble = .07f; o.folds = b.fine() ? .035f : 0.f;
    b.lathe(M::Cloth, at({}), body, b.fine() ? b.rs() * 2 : b.rs(), 1, o);
    Builder::LatheOpts tuft; tuft.capEnd = true; tuft.wobble = .15f; tuft.folds = b.fine() ? .12f : 0.f;
    b.lathe(M::Cloth, at({}), {{R * .2f, H * .93f}, {R * .36f, H * .97f}, {R * .4f, H * .99f}, {R * .26f, H}}, b.fine() ? b.rs() * 2 : b.rs(2), 2, tuft);
    if (b.fine()) {
        // Sewn-on patch (same surface, slightly raised) in a darker cloth.
        b.dye = {.6f, .5f, .38f};
        Builder::LatheOpts patch = o; patch.a0 = .3f; patch.a1 = 1.1f; patch.scale = 1.012f; patch.capStart = false;
        b.lathe(M::Cloth, at({}), {{R, H * .2f}, {R * 1.01f, H * .35f}, {R * .97f, H * .5f}}, 8, 1, patch);
    }
    b.dye = {1, 1, 1};
    if (b.fine()) {
        // Wrapped rope tie with two hanging ends.
        for (int k = 0; k < 3; ++k) b.torus(M::Rope, at({0, H * .915f + k * .011f, 0}), R * .23f, .007f, b.rs(), 5, 3);
        for (float s : {-1.f, 1.f}) {
            std::vector<Vec3> end;
            for (int i = 0; i <= 6; ++i) {
                const float t = i / 6.f;
                end.push_back({s * (R * .25f + .05f * t), H * .925f - .12f * t * t, R * .2f + .02f * t});
            }
            b.tube(M::Rope, end, {.007f}, 5, 4);
        }
    } else if (b.mid()) {
        b.torus(M::Rope, at({0, H * .925f, 0}), R * .22f, .012f, b.rs(), 5, 3);
    }
    b.cylindrical = true;
    b.socket("grab", {0, H * .92f, 0}, {0, 1, 0});
}

// ---------------------------------------------------------------- lighting
void candle(Builder& b, Vec3 base, float h, float r, unsigned salt) {
    if (b.fine()) {
        // Slightly irregular, melted top with a crater and drips.
        b.turned(M::Wax, base, base + Vec3{0, h, 0}, {{0, r}, {.7f, r * .98f}, {.95f, r * 1.02f}, {.98f, r * .9f}, {1, r * .55f}}, b.rs(2), salt);
        for (int k = 0; k < 3; ++k) {
            const float a = kTwoPi * b.hashUnit(salt + k, 7);
            const Vec3 d{dm::cos(a), 0, dm::sin(a)};
            const float len = h * (.15f + .35f * b.hashUnit(salt + k, 8));
            b.tube(M::Wax, {base + d * (r * .98f) + Vec3{0, h * .98f, 0}, base + d * (r * 1.04f) + Vec3{0, h * .98f - len * .5f, 0},
                            base + d * (r * 1.02f) + Vec3{0, h * .98f - len, 0}}, {r * .22f, r * .2f, r * .14f}, 5, salt + 1);
        }
        b.dye = {.15f, .12f, .1f};
        b.cyl(M::Rope, base + Vec3{0, h * .98f, 0}, base + Vec3{0, h + .012f, 0}, .0015f, .001f, 4, 0);
        b.dye = {1, 1, 1};
    } else {
        b.cyl(M::Wax, base, base + Vec3{0, h, 0}, r, r * .96f, b.rs(2), salt);
    }
    b.flame(base + Vec3{0, h + .004f, 0}, .045f);
}

void candlestick(Builder& b) {
    const float Hs = b.v(.22f, .12f), Hc = b.v(.16f, .2f);
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    std::vector<Vec2> path = b.detail == 2
        ? std::vector<Vec2>{{.08f, 0}, {.05f, .02f}, {.015f, .04f}, {.014f, Hs - .02f}, {.05f, Hs - .01f}, {.05f, Hs}}
        : b.fine() ? std::vector<Vec2>{{.08f, .008f}, {.085f, .012f}, {.083f, .018f}, {.06f, .024f}, {.04f, .034f}, {.03f, .05f},
                                       {.017f, .06f}, {.024f, .07f}, {.015f, .08f}, {.012f, Hs * .4f}, {.022f, Hs * .44f},
                                       {.03f, Hs * .5f}, {.022f, Hs * .56f}, {.013f, Hs * .6f}, {.012f, Hs * .8f}, {.019f, Hs * .84f},
                                       {.013f, Hs - .025f}, {.045f, Hs - .016f}, {.058f, Hs - .01f}, {.06f, Hs - .004f},
                                       {.054f, Hs}, {.03f, Hs + .002f}}
                   : std::vector<Vec2>{{.08f, 0}, {.08f, .01f}, {.05f, .02f}, {.016f, .04f}, {.014f, Hs * .45f},
                                       {.026f, Hs * .5f}, {.014f, Hs * .55f}, {.013f, Hs - .02f}, {.05f, Hs - .012f},
                                       {.052f, Hs}, {.03f, Hs + .004f}};
    b.lathe(M::Bronze, at({}), path, b.fine() ? b.rs() * 2 : b.rs(), 1, o);
    if (b.fine()) {
        // Three ball feet and a scalloped drip pan rim.
        for (int k = 0; k < 3; ++k) {
            const float a = kTwoPi * k / 3.f + kPi * .5f;
            b.turned(M::Bronze, {.065f * dm::cos(a), 0, .065f * dm::sin(a)}, {.065f * dm::cos(a), .012f, .065f * dm::sin(a)},
                     {{0, .004f}, {.3f, .009f}, {.7f, .009f}, {1, .006f}}, 8, 2);
        }
        for (int k = 0; k < 8; ++k) {
            const float a = kTwoPi * k / 8.f;
            b.stud(M::Bronze, {.058f * dm::cos(a), Hs - .006f, .058f * dm::sin(a)}, {dm::cos(a), .6f, dm::sin(a)}, .009f, 3);
        }
        // Thumb ring on the stem.
        b.torus(M::Bronze, rotZ({.045f, Hs * .5f, 0}, kPi * .5f), .02f, .004f, 12, 5, 4);
    }
    candle(b, {0, Hs, 0}, Hc, .018f, 10);
    b.light({0, Hs + Hc + .025f, 0}, .5f, 3.f);
    b.cylindrical = true;
    b.socket("light", {0, Hs + Hc + .025f, 0}, {0, 1, 0});
    b.socket("grip", {0, Hs * .5f, 0}, {0, 1, 0});
}

void lantern(Builder& b) {
    const float S = b.v(.13f, .08f), H = b.v(.34f, .08f), h = H - .1f, yc = .02f + h * .5f;
    const float fy = b.fine() ? .012f : 0.f; // raised on ball feet at LOD 0
    b.box(M::Iron, {0, .01f + fy, 0}, {S, .01f, S}, 1);
    if (b.fine()) for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
        b.turned(M::Iron, {sx * (S - .015f), 0, sz * (S - .015f)}, {sx * (S - .015f), fy, sz * (S - .015f)}, {{0, .005f}, {.5f, .011f}, {1, .006f}}, 8, 1);
    for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
        b.box(M::Iron, {sx * (S - .008f), yc + fy, sz * (S - .008f)}, {.008f, h * .5f, .008f}, 2);
    for (float s : {-1.f, 1.f}) {
        b.box(M::Horn, {0, yc + fy, s * (S - .008f)}, {S - .016f, h * .5f, .003f}, 3);
        b.box(M::Horn, {s * (S - .008f), yc + fy, 0}, {.003f, h * .5f, S - .016f}, 3);
        if (b.fine()) {
            // Diamond lattice over the horn panes.
            for (float d : {-1.f, 1.f}) {
                b.beam(M::Iron, {-(S - .016f), yc + fy - d * h * .45f, s * (S - .004f)}, {S - .016f, yc + fy + d * h * .45f, s * (S - .004f)}, .002f, .0025f, 4, {0, 0, 1});
                b.beam(M::Iron, {s * (S - .004f), yc + fy - d * h * .45f, -(S - .016f)}, {s * (S - .004f), yc + fy + d * h * .45f, S - .016f}, .002f, .0025f, 4, {1, 0, 0});
            }
            b.box(M::Iron, {0, yc + fy, s * (S - .004f)}, {S - .016f, .006f, .002f}, 4);
            b.box(M::Iron, {s * (S - .004f), yc + fy, 0}, {.002f, .006f, S - .016f}, 4);
            b.box(M::Iron, {0, .02f + fy + h - .006f, s * (S - .004f)}, {S - .008f, .006f, .003f}, 4);
            b.box(M::Iron, {s * (S - .004f), .02f + fy + h - .006f, 0}, {.003f, .006f, S - .008f}, 4);
        }
    }
    Builder::LatheOpts o; o.capStart = o.capEnd = true; o.a0 = kPi * .25f; o.a1 = kPi * 2.25f;
    b.lathe(M::Iron, at({0, fy, 0}), {{S * 1.414f + .01f, .02f + h}, {S * .4f, H - .02f}, {.015f, H}}, 4, 5, o);
    if (b.fine()) {
        // Vented chimney cap, finial and two hinged hanging rings.
        for (int k = 0; k < 8; ++k) {
            const float a = kTwoPi * k / 8.f;
            b.box(M::Iron, {.03f * dm::cos(a), H + fy + .012f, .03f * dm::sin(a)}, {.004f, .012f, .004f}, 6);
        }
        b.cyl(M::Iron, {0, H + fy, 0}, {0, H + fy + .006f, 0}, .04f, .04f, b.rs(2), 6);
        b.cyl(M::Iron, {0, H + fy + .024f, 0}, {0, H + fy + .03f, 0}, .045f, .035f, b.rs(2), 6);
        b.turned(M::Iron, {0, H + fy + .03f, 0}, {0, H + fy + .055f, 0}, {{0, .006f}, {.5f, .012f}, {1, .002f}}, 8, 6);
        b.cyl(M::Iron, {S - .01f, yc + fy - h * .3f, S}, {S - .01f, yc + fy + h * .3f, S}, .004f, .004f, 6, 2);
    }
    if (b.mid()) b.torus(M::Iron, rotX({0, H + fy + .075f, 0}, kPi * .5f), .03f, .005f, b.rs(), 5, 7);
    candle(b, {0, .02f + fy, 0}, .1f, .015f, 8);
    b.light({0, .15f + fy, 0}, .7f, 4.f);
    b.socket("hang", {0, H + fy + .1f, 0}, {0, 1, 0});
    b.socket("light", {0, .15f + fy, 0}, {0, 1, 0});
}

void wallTorch(Builder& b) {
    const float len = b.v(.5f, .1f);
    if (b.fine()) {
        // Shaped backplate (pointed ends) with nails.
        b.prism(M::Iron, at({0, 0, .005f}), {{0, 0}, {.04f, .04f}, {.045f, .2f}, {0, .24f}, {-.045f, .2f}, {-.04f, .04f}}, .005f, 1);
        for (float y : {.025f, .215f}) b.stud(M::Iron, {0, y, .01f}, {0, 0, 1}, .008f, 2);
        // Scrolled bracket under the arm.
        auto curl = Builder::spiral({0, .1f, .07f}, {0, 0, -1}, {0, -1, 0}, .045f, .01f, -kPi * .4f, kTwoPi * .8f, 18);
        b.tube(M::Iron, curl, {.005f}, 5, 3);
    } else {
        b.box(M::Iron, {0, .12f, .006f}, {.035f, .12f, .006f}, 1);
    }
    b.beam(M::Iron, {0, .07f, .012f}, {0, .18f, .125f}, .008f, .008f, 3);
    const Vec3 ring{0, .18f, .15f}, d = fuhgl::math::normalize(Vec3{0, 1, .18f});
    b.torus(M::Iron, at(ring), .03f, .006f, b.rs(), 5, 4);
    if (b.fine()) b.torus(M::Iron, at(ring - d * .1f), .026f, .004f, b.rs(), 4, 4);
    const Vec3 bottom = ring - d * (len * .32f), top = ring + d * (len * .68f);
    b.cyl(M::Wood, bottom, top, .016f, .021f, b.rs(2), 5);
    b.dye = {.45f, .38f, .30f};
    if (b.fine()) {
        // Pitch-soaked wrapping: cloth core with a helical rope binding.
        b.dye = {.32f, .27f, .22f};
        b.turned(M::Cloth, top - d * .11f, top + d * .025f, {{0, .024f}, {.3f, .033f}, {.7f, .035f}, {1, .026f}}, b.rs(), 6);
        b.dye = {.45f, .38f, .30f};
        const Vec3 side = fuhgl::math::normalize(fuhgl::math::cross(d, Vec3{1, 0, 0})), side2 = fuhgl::math::cross(d, side);
        std::vector<Vec3> helix;
        for (int i = 0; i <= 40; ++i) {
            const float t = i / 40.f, a = kTwoPi * 4.f * t;
            helix.push_back(top - d * (.1f - .11f * t) + (side * dm::cos(a) + side2 * dm::sin(a)) * .035f);
        }
        b.tube(M::Rope, helix, {.004f}, 4, 7);
    } else {
        b.cyl(M::Rope, top - d * .1f, top + d * .02f, .03f, .032f, b.rs(), 6);
    }
    b.dye = {1, 1, 1};
    b.flame(top + d * .02f, .2f, d);
    b.light(top + d * .1f, 1.2f, 6.f);
    b.socket("mount", {0, .12f, 0}, {0, 0, -1});
    b.socket("light", top + d * .1f, {0, 1, 0});
    b.socket("grab", ring - d * .1f, d);
}

void brazier(Builder& b) {
    const float Hb = b.v(.7f, .08f), R = b.v(.32f, .1f);
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    b.lathe(M::Iron, at({}), {{R * .35f, Hb - .16f}, {R * .75f, Hb - .11f}, {R, Hb}, {R + .015f, Hb},
                              {R + .015f, Hb + .012f}, {R - .008f, Hb + .012f}, {R * .72f, Hb - .1f},
                              {R * .33f, Hb - .145f}}, b.fine() ? b.rs() * 2 : b.rs(), 1, o);
    Vec3 foot[3], top[3];
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        top[k] = d * (R * .62f) + Vec3{0, Hb - .12f, 0};
        foot[k] = d * (R * 1.05f) + Vec3{0, .03f, 0};
        if (b.fine()) {
            // Bowed leg ending in an outward scroll foot.
            std::vector<Vec3> leg;
            for (int i = 0; i <= 10; ++i) {
                const float t = i / 10.f;
                leg.push_back(lerp(top[k], foot[k] + Vec3{0, .03f, 0}, t) + d * (.05f * dm::sin(kPi * t)));
            }
            b.tube(M::Iron, leg, {.015f}, 6, 2);
            b.box(M::Iron, foot[k] + d * .03f - Vec3{0, .028f, 0}, {.014f, .002f, .014f}, 3);
            auto curl = Builder::spiral(foot[k] + d * .03f + Vec3{0, .0118f, 0}, d * -1.f, {0, 1, 0}, .03f, .008f, -kPi * .5f, kTwoPi * .75f, 14);
            curl.insert(curl.begin(), foot[k] + Vec3{0, .03f, 0});
            b.tube(M::Iron, curl, {.009f}, 6, 3);
            // Ring handles riveted under the rim.
            const Vec3 hd{dm::cos(a + kPi / 3.f), 0, dm::sin(a + kPi / 3.f)};
            b.stud(M::Iron, hd * (R * .95f) + Vec3{0, Hb - .03f, 0}, hd, .012f, 4);
            Frame ring; ring.o = hd * (R + .03f) + Vec3{0, Hb - .06f, 0}; ring.x = hd; ring.z = {0, 1, 0}; ring.y = fuhgl::math::cross(ring.z, ring.x);
            b.torus(M::Iron, ring, .03f, .005f, 12, 4, 4);
        } else {
            b.cyl(M::Iron, foot[k], top[k], .014f, .016f, b.rs(2), 2);
            if (b.mid()) b.box(M::Iron, foot[k] - Vec3{0, .01f, 0}, {.035f, .01f, .035f}, 3);
        }
    }
    if (b.fine()) for (int k = 0; k < 12; ++k) {
        const float a = kTwoPi * k / 12.f;
        b.stud(M::Iron, {(R + .015f) * dm::cos(a), Hb + .012f, (R + .015f) * dm::sin(a)}, {0, 1, 0}, .006f, 5);
    }
    if (b.mid()) {
        const float f = .2f / (Hb - .14f), rr = R * (1.05f + (.62f - 1.05f) * f) + (b.fine() ? .04f : 0.f);
        b.torus(M::Iron, at({0, .02f + (Hb - .14f) * f + (b.fine() ? .02f : 0.f), 0}), rr, .007f, b.rs(), 4, 4);
        const int coals = b.fine() ? 26 : 6;
        for (int i = 0; i < coals; ++i) {
            const float a = kTwoPi * b.hashUnit(100 + i, 1), rad = R * .62f * std::sqrt(b.hashUnit(100 + i, 2));
            const float s = .03f + .03f * b.hashUnit(100 + i, 3);
            const bool glowing = b.p.lit && b.hashUnit(100 + i, 5) < .35f;
            b.dye = glowing ? Vec3{3.2f, 1.2f, .5f} : Vec3{.22f, .2f, .19f};
            b.obox(M::Stone, rotY({rad * dm::cos(a), Hb - .1f + .04f * b.hashUnit(100 + i, 4) * (1.f - rad / R), rad * dm::sin(a)}, a),
                   {s, s * .7f, s * .8f}, 100 + i);
        }
        b.dye = {1, 1, 1};
        for (int i = 0; i < (b.fine() ? 5 : 3); ++i) {
            const float a = kTwoPi * i / (b.fine() ? 5.f : 3.f) + .4f;
            b.flame({R * .28f * dm::cos(a), Hb - .07f, R * .28f * dm::sin(a)}, .2f + .08f * b.p.variation * b.hashUnit(200 + i, 1));
        }
    } else {
        b.dye = {.22f, .2f, .19f};
        b.cyl(M::Stone, {0, Hb - .13f, 0}, {0, Hb - .05f, 0}, R * .55f, R * .72f, b.rs(), 100);
        b.dye = {1, 1, 1};
        b.flame({0, Hb - .06f, 0}, .3f);
    }
    b.light({0, Hb + .15f, 0}, 2.f, 7.f);
    b.cylindrical = true;
    b.socket("fuel", {0, Hb - .05f, 0}, {0, 1, 0});
    b.socket("light", {0, Hb + .15f, 0}, {0, 1, 0});
}

void chandelier(Builder& b) {
    const float R = b.v(.45f, .1f), Hc = b.v(1.f, .1f), y = .12f;
    b.torus(M::Wood, at({0, y, 0}), R, .035f, b.rs() * 2, b.mid() ? 6 : 4, 1);
    if (b.fine()) {
        // Iron bands around the wooden wheel, turned hub with a hanging pendant.
        for (int k = 0; k < 6; ++k) {
            const float a = kTwoPi * k / 6.f + kPi / 6.f;
            Frame band; band.o = Vec3{dm::cos(a), 0, dm::sin(a)} * R + Vec3{0, y, 0};
            band.x = {dm::cos(a), 0, dm::sin(a)}; band.z = {0, 1, 0};
            band.y = fuhgl::math::cross(band.z, band.x);
            b.torus(M::Iron, band, .038f, .005f, 12, 4, 7);
        }
        b.turned(M::Wood, {0, 0, 0}, {0, y + .07f, 0}, {{0, .004f}, {.12f, .025f}, {.3f, .015f}, {.45f, .04f}, {.6f, .055f}, {.8f, .05f}, {.9f, .03f}, {1, .02f}}, b.rs(), 2);
    } else {
        b.cyl(M::Wood, {0, y - .045f, 0}, {0, y + .045f, 0}, .05f, .05f, b.rs(), 2);
    }
    const int chains = 4;
    for (int k = 0; k < chains; ++k) {
        const float a = kTwoPi * k / chains + kPi * .25f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        if (b.mid()) b.beam(M::Wood, d * .04f + Vec3{0, y, 0}, d * (R - .02f) + Vec3{0, y, 0}, .018f, .018f, 3, {0, 1, 0});
        if (b.fine()) {
            // S-scroll decoration on top of each spoke.
            const Vec3 mid = d * (R * .55f) + Vec3{0, y + .02f, 0};
            auto s1 = Builder::spiral(mid - d * .045f + Vec3{0, .03f, 0}, d, {0, 1, 0}, .03f, .008f, -kPi * .5f, kPi * 1.3f, 12);
            auto s2 = Builder::spiral(mid + d * .045f + Vec3{0, .03f, 0}, d * -1.f, {0, 1, 0}, .03f, .008f, -kPi * .5f, kPi * 1.3f, 12);
            b.tube(M::Iron, s1, {.004f}, 4, 5);
            b.tube(M::Iron, s2, {.004f}, 4, 5);
        }
        const Vec3 from = d * R + Vec3{0, y + .03f, 0}, to{0, Hc, 0};
        if (b.fine()) {
            const float len = fuhgl::math::length(to - from);
            const int links = static_cast<int>(len / .045f);
            const Vec3 dir = (to - from) / len;
            for (int i = 0; i < links; ++i) {
                // Ring plane (frame xz) contains the chain direction and turns 90 degrees per link.
                const Frame f = along(from + dir * (.045f * (i + .5f)), dir, d);
                Frame link; link.o = f.o; link.x = f.y; link.z = (i % 2) ? f.x : f.z;
                link.y = fuhgl::math::cross(link.z, link.x);
                b.torus(M::Iron, link, .018f, .0035f, 6, 4, 4);
            }
        } else if (b.mid()) {
            b.cyl(M::Iron, from, to, .004f, .004f, 4, 4);
        } else {
            b.beam(M::Iron, from, to, .004f, .004f, 4);
        }
    }
    if (b.mid()) b.torus(M::Iron, rotX({0, Hc + .03f, 0}, kPi * .5f), .03f, .006f, b.rs(), 5, 5);
    for (int k = 0; k < 6; ++k) {
        const float a = kTwoPi * k / 6.f;
        const Vec3 c = Vec3{dm::cos(a), 0, dm::sin(a)} * R + Vec3{0, y + .035f, 0};
        if (b.fine()) {
            // Drip pan with a turned socket.
            Builder::LatheOpts pan; pan.capStart = pan.capEnd = true;
            b.lathe(M::Iron, at(c), {{.012f, 0}, {.04f, .006f}, {.045f, .012f}, {.04f, .012f}, {.02f, .008f}, {.02f, .028f}, {.024f, .03f}, {.019f, .032f}}, b.rs(), 6, pan);
            candle(b, c + Vec3{0, .03f, 0}, .12f, .016f, 10 + k * 2);
        } else {
            if (b.mid()) b.cyl(M::Iron, c, c + Vec3{0, .012f, 0}, .03f, .032f, b.rs(2), 6);
            candle(b, c + Vec3{0, b.mid() ? .012f : 0.f, 0}, .12f, .016f, 10 + k * 2);
        }
        char name[16];
        std::snprintf(name, sizeof name, "light_%d", k);
        b.socket(name, c + Vec3{0, .19f, 0}, {0, 1, 0});
    }
    b.light({0, y + .2f, 0}, 1.6f, 7.f);
    b.socket("hang", {0, Hc + .06f, 0}, {0, 1, 0});
}

// ---------------------------------------------------------------- PA-2d additions
void lectern(Builder& b) {
    const float H = b.v(1.12f, .06f), W = b.v(.52f, .08f), D = b.v(.4f, .08f), tilt = .5f;
    const float top = H - .1f;
    // Cross feet, central post and (LOD <= 1) four diagonal braces.
    b.box(M::Wood, {0, .04f, 0}, {.3f, .04f, .045f}, 1);
    b.box(M::Wood, {0, .04f, 0}, {.045f, .04f, .3f}, 1);
    b.box(M::Wood, {0, .08f + (top - .08f) * .5f, 0}, {.042f, (top - .08f) * .5f, .042f}, 2);
    if (b.mid()) for (int k = 0; k < 4; ++k) {
        const float a = kPi * .5f * k;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        b.beam(M::Wood, d * .22f + Vec3{0, .08f, 0}, d * .045f + Vec3{0, .36f, 0}, .016f, .016f, 3, {d.z, 0, -d.x});
    }
    if (b.fine()) {
        // Chamfered knop on the post and pegs through the feet.
        b.box(M::Wood, {0, top * .55f, 0}, {.055f, .03f, .055f}, 4);
        for (int k = 0; k < 4; ++k) {
            const float a = kPi * .5f * k;
            b.stud(M::Iron, Vec3{dm::cos(a) * .26f, .08f, dm::sin(a) * .26f}, {0, 1, 0}, .008f, 5);
        }
    }
    // Sloped desk: head block on the post, board tilted toward the reader (+z), book ledge.
    b.box(M::Wood, {0, top + .02f, 0}, {.12f, .03f, .1f}, 6);
    const Frame f = rotX({0, top + .07f, 0}, tilt);
    b.obox(M::Wood, f, {W * .5f, .014f, D * .5f}, 7);
    b.obox(M::Wood, Frame{f.point({0, .03f, D * .5f - .012f}), f.x, f.y, f.z}, {W * .5f, .02f, .012f}, 8);
    if (b.mid()) for (float sx : {-1.f, 1.f})
        b.obox(M::Wood, Frame{f.point({sx * (W * .5f - .02f), -.04f, 0}), f.x, f.y, f.z}, {.015f, .03f, D * .45f}, 9);
    if (b.fine()) {
        // Open book: leather cover, two page blocks, a cloth bookmark.
        b.obox(M::Leather, Frame{f.point({0, .018f, -.01f}), f.x, f.y, f.z}, {.2f, .004f, .14f}, 10);
        b.dye = {1.15f, 1.12f, 1.f};
        for (float sx : {-1.f, 1.f})
            b.obox(M::Cloth, Frame{f.point({sx * .095f, .03f, -.01f}), f.x, f.y, f.z}, {.093f, .009f, .13f}, 11);
        b.dye = {.7f, .12f, .1f};
        b.obox(M::Cloth, Frame{f.point({.01f, .04f, .05f}), f.x, f.y, f.z}, {.006f, .0015f, .1f}, 12);
        b.dye = {1, 1, 1};
    }
    b.socket("book", f.point({0, .04f, 0}), f.y);
    b.socket("reader", {0, 0, .55f}, {0, 0, -1});
}

void grindstone(Builder& b) {
    const float R = b.v(.36f, .1f), Wt = b.v(.09f, .15f), L = b.v(.9f, .08f);
    const float axleY = R + .24f, zr = Wt * .5f + .07f, legH = axleY - .1f;
    // Trestle frame: two rails along x, four legs, stretchers.
    for (float sz : {-1.f, 1.f}) {
        b.box(M::Wood, {0, axleY - .06f, sz * zr}, {L * .5f, .04f, .035f}, 1);
        for (float sx : {-1.f, 1.f})
            b.box(M::Wood, {sx * (L * .5f - .07f), legH * .5f, sz * zr}, {.035f, legH * .5f, .035f}, 2);
        if (b.mid()) b.box(M::Wood, {0, .12f, sz * zr}, {L * .5f - .07f, .025f, .025f}, 3);
    }
    if (b.mid()) for (float sx : {-1.f, 1.f})
        b.box(M::Wood, {sx * (L * .5f - .07f), .12f, 0}, {.025f, .025f, zr}, 3);
    // Water trough under the wheel.
    const float tw = R * .7f, tz = Wt * .5f + .03f;
    if (b.mid()) {
        b.box(M::Wood, {0, .02f, 0}, {tw, .02f, tz}, 4);
        for (float s : {-1.f, 1.f}) {
            b.box(M::Wood, {0, .08f, s * (tz - .01f)}, {tw, .06f, .01f}, 4);
            b.box(M::Wood, {s * (tw - .01f), .08f, 0}, {.01f, .06f, tz - .02f}, 4);
        }
    } else {
        b.box(M::Wood, {0, .07f, 0}, {tw, .07f, tz}, 4);
    }
    // Stone wheel on an iron axle, crank on the front (+z).
    const Vec3 c{0, axleY, 0};
    b.cyl(M::Stone, c - Vec3{0, 0, Wt * .5f}, c + Vec3{0, 0, Wt * .5f}, R, R, b.fine() ? b.rs() * 2 : b.rs(), 5);
    const float zEnd = zr + .09f;
    b.cyl(M::Iron, c - Vec3{0, 0, zr + .05f}, c + Vec3{0, 0, zEnd}, .02f, .02f, b.rs(3), 6);
    if (b.mid()) for (float s : {-1.f, 1.f}) b.cyl(M::Iron, c + Vec3{0, 0, s * Wt * .5f}, c + Vec3{0, 0, s * (Wt * .5f + .015f)}, .07f, .07f, b.rs(2), 7);
    const Vec3 ce = c + Vec3{0, 0, zEnd}, hp = ce + Vec3{0, -.2f, .0f};
    b.beam(M::Iron, ce, hp, .015f, .008f, 8, {1, 0, 0});
    b.cyl(M::Wood, hp + Vec3{0, 0, .005f}, hp + Vec3{0, 0, .14f}, .018f, .02f, b.rs(3), 9);
    if (b.fine()) {
        // Wear groove ring and iron bearing blocks on the rails.
        b.dye = {.85f, .85f, .82f};
        b.cyl(M::Stone, c - Vec3{0, 0, Wt * .2f}, c + Vec3{0, 0, Wt * .2f}, R * 1.003f, R * 1.003f, b.rs() * 2, 10);
        b.dye = {1, 1, 1};
        for (float sz : {-1.f, 1.f}) b.box(M::Iron, {0, axleY - .01f, sz * zr}, {.05f, .015f, .04f}, 11);
    }
    b.socket("grip", hp + Vec3{0, 0, .1f}, {0, 0, 1});
    b.socket("work", c + Vec3{0, R, 0}, {0, 1, 0});
}

void scythe(Builder& b) {
    // Lies on the ground along x: curved snath (handle), two nibs (grips), blade at +x.
    const float L = b.v(1.5f, .08f), r = .018f, y = r * 1.25f;
    std::vector<Vec3> snath;
    const int n = b.fine() ? 12 : b.mid() ? 5 : 2;
    for (int i = 0; i <= n; ++i) {
        const float t = static_cast<float>(i) / n;
        snath.push_back({-L * .5f + L * t, y, .09f * dm::sin(kPi * t)});
    }
    b.tube(M::Wood, snath, {r * .9f, r}, b.rs(2), 1);
    for (float t : {.18f, .55f}) {
        const Vec3 base{-L * .5f + L * t, y, .09f * dm::sin(kPi * t)};
        b.beam(M::Wood, base, base + Vec3{0, .02f, -.13f}, .014f, .014f, 2, {1, 0, 0});
        if (b.mid()) b.cyl(M::Wood, base + Vec3{0, .02f, -.13f}, base + Vec3{0, .02f, -.16f}, .014f, .011f, b.rs(3), 2);
    }
    // Iron collar (tang ring) and the curved blade lying flat, sweeping toward -z.
    const Vec3 heel{L * .5f, y, 0};
    b.cyl(M::Iron, heel - Vec3{.06f, 0, 0}, heel + Vec3{.005f, 0, 0}, r * 1.25f, r * 1.25f, b.rs(2), 3);
    const float BL = b.v(.75f, .08f);
    const int m = b.fine() ? 14 : b.mid() ? 6 : 2;
    for (int i = 0; i < m; ++i) {
        const float t0 = static_cast<float>(i) / m, t1 = static_cast<float>(i + 1) / m;
        auto spine = [&](float t) { return heel + Vec3{.04f + .06f * dm::sin(kPi * t), -y + .004f, -BL * t}; };
        const float w0 = .06f * (1.f - .85f * t0), w1 = .06f * (1.f - .85f * t1);
        const Vec3 a = spine(t0), c = spine(t1);
        b.obox(M::Iron, along((a + c) * .5f + Vec3{w0 * .5f + w1 * .5f, 0, 0} * .5f, c - a, {0, 1, 0}),
               {.002f, fuhgl::math::length(c - a) * .5f + .001f, (w0 + w1) * .25f}, 4);
    }
    if (b.fine()) b.cyl(M::Iron, heel + Vec3{.02f, 0, .01f}, heel + Vec3{.06f, 0, .01f}, .008f, .008f, 6, 5); // wedge
    b.socket("grip", {-L * .5f + L * .18f, y + .02f, .09f * dm::sin(kPi * .18f) - .14f}, {0, 1, 0});
    b.socket("tip", heel + Vec3{.04f, 0, -BL}, {0, 0, -1});
}

void cauldron(Builder& b) {
    const float R = b.v(.3f, .1f), Hp = b.v(.4f, .08f), y0 = .07f;
    const std::vector<Vec2> path = b.detail == 2
        ? std::vector<Vec2>{{0, y0}, {R * .7f, y0 + .01f}, {R, y0 + Hp * .5f}, {R * .88f, y0 + Hp}, {R * .8f, y0 + Hp},
                            {R * .82f, y0 + Hp * .5f}, {0, y0 + .03f}}
        : std::vector<Vec2>{{0, y0}, {R * .55f, y0 + .008f}, {R * .86f, y0 + Hp * .18f}, {R, y0 + Hp * .45f},
                            {R * .95f, y0 + Hp * .75f}, {R * .86f, y0 + Hp * .92f}, {R * .9f, y0 + Hp * .97f},
                            {R * .9f, y0 + Hp}, {R * .83f, y0 + Hp}, {R * .8f, y0 + Hp * .9f}, {R * .9f, y0 + Hp * .5f},
                            {R * .78f, y0 + Hp * .2f}, {R * .45f, y0 + .04f}, {0, y0 + .03f}};
    b.lathe(M::Iron, at({}), path, b.fine() ? b.rs() * 2 : b.rs(), 1);
    // Three short legs.
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        const Vec3 top = d * (R * .55f) + Vec3{0, y0 + .03f, 0}, foot = grounded(d * (R * .66f), top, .02f);
        b.cyl(M::Iron, foot, top, .02f, .028f, b.rs(3), 2);
    }
    // Lugs and a bail handle arching over the pot.
    const float yr = y0 + Hp * .93f, hr = R * .9f;
    for (float s : {-1.f, 1.f}) b.box(M::Iron, {s * (hr + .01f), yr, 0}, {.012f, .025f, .02f}, 3);
    if (b.mid()) {
        Frame f; f.o = {0, yr + .01f, 0}; f.x = {1, 0, 0}; f.y = {0, 0, -1}; f.z = {0, 1, 0};
        b.torus(M::Iron, f, hr + .02f, .008f, b.fine() ? 24 : 10, b.fine() ? 6 : 4, 4, 0, kPi);
    }
    if (b.fine()) {
        // Cast seam and a dark stew surface inside.
        b.torus(M::Iron, at({0, y0 + Hp * .45f, 0}), R * 1.002f, .004f, b.rs() * 2, 4, 5);
        b.dye = {.45f, .3f, .18f};
        b.cyl(M::Cloth, {0, y0 + Hp * .66f, 0}, {0, y0 + Hp * .67f, 0}, R * .85f, R * .85f, b.rs(), 6);
        b.dye = {1, 1, 1};
    }
    b.cylindrical = true;
    b.socket("contents", {0, y0 + Hp * .7f, 0}, {0, 1, 0});
    b.socket("hang", {0, yr + hr + .03f, 0}, {0, 1, 0});
}

void pricketStand(Builder& b) {
    const float H = b.v(1.35f, .08f), R = b.v(.28f, .08f), arm = b.v(.2f, .1f);
    // Tripod of splayed legs with scrolled feet.
    const Vec3 hub{0, .24f, 0};
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        b.cyl(M::Iron, grounded(d * R, hub, .012f), hub, .012f, .014f, b.rs(3), 1);
        if (b.fine()) {
            auto curl = Builder::spiral(d * (R - .04f) + Vec3{0, .045f, 0}, d, {0, 1, 0}, .035f, .008f, -kPi * .5f, kTwoPi * .7f, 14);
            b.tube(M::Iron, curl, {.006f}, 5, 2);
        }
    }
    // Stem with knops, crossbar, three drip pans with candles on prickets.
    b.turned(M::Iron, hub, {0, H, 0}, b.fine() ? std::vector<Vec2>{{0, .02f}, {.05f, .014f}, {.3f, .012f}, {.33f, .026f},
                                                                   {.36f, .012f}, {.7f, .011f}, {.73f, .022f}, {.76f, .011f}, {1, .012f}}
                                              : std::vector<Vec2>{{0, .018f}, {1, .012f}}, b.rs(2), 3);
    b.cyl(M::Iron, {-arm, H, 0}, {arm, H, 0}, .01f, .01f, b.rs(3), 4);
    if (b.mid()) for (float s : {-1.f, 1.f}) {
        auto sc = Builder::spiral({s * arm * .5f, H - .05f, 0}, {s, 0, 0}, {0, 1, 0}, .04f, .01f, kPi * .5f, kTwoPi * 1.1f, b.fine() ? 14 : 6);
        b.tube(M::Iron, sc, {.005f}, 4, 5);
    }
    int i = 0;
    for (float x : {-arm, 0.f, arm}) {
        const float yp = x == 0.f ? H + .06f : H + .01f;
        if (x == 0.f) b.cyl(M::Iron, {0, H, 0}, {0, yp, 0}, .01f, .01f, b.rs(3), 4);
        Builder::LatheOpts o; o.capStart = o.capEnd = true;
        b.lathe(M::Iron, at({x, yp, 0}), {{.012f, 0}, {.055f, .008f}, {.06f, .02f}, {.05f, .02f}, {.01f, .01f}}, b.rs(2), 6, o);
        if (b.fine()) b.cyl(M::Iron, {x, yp + .01f, 0}, {x, yp + .06f, 0}, .004f, .001f, 5, 7);
        candle(b, {x, yp + .012f, 0}, x == 0.f ? .2f : .16f, .02f, 10 + static_cast<unsigned>(i++));
    }
    const Vec3 lp{0, H + .06f + .2f + .03f, 0};
    b.light(lp, .9f, 5.f);
    b.cylindrical = true;
    b.socket("light", lp, {0, 1, 0});
    b.socket("grip", {0, H * .6f, 0}, {0, 1, 0});
}

// ---------------------------------------------------------------- PA-2e: chapel, cell and kitchen props
/// Stone altar block with a cloth front and runner; candles go on the "candle_*" sockets.
void altar(Builder& b) {
    const float W = b.v(1.6f, .12f), D = b.v(.7f, .1f), H = b.v(1.02f, .05f);
    const float plinth = .12f, slab = .1f, y0 = plinth, y1 = H - slab, yc = (y0 + y1) * .5f;
    b.box(M::Stone, {0, plinth * .5f, 0}, {W * .5f + .08f, plinth * .5f, D * .5f + .08f}, 1);
    b.box(M::Stone, {0, yc, 0}, {W * .5f - .04f, (y1 - y0) * .5f, D * .5f - .04f}, 2);
    b.box(M::Stone, {0, H - slab * .5f, 0}, {W * .5f + .04f, slab * .5f, D * .5f + .04f}, 3);
    if (b.mid()) {
        // Red antependium on the front and a runner over the top.
        b.dye = {.52f, .08f, .1f};
        const float zf = D * .5f - .04f + .007f;
        b.box(M::Cloth, {0, (y0 + .05f + y1) * .5f, zf}, {W * .5f - .12f, (y1 - y0 - .05f) * .5f, .006f}, 4);
        b.box(M::Cloth, {0, H + .004f, 0}, {W * .5f - .02f, .004f, D * .28f}, 5);
        b.dye = {1, 1, 1};
    }
    if (b.fine()) {
        // Blind panels in the block, a bronze hem and a small cross on the cloth.
        b.dye = {.78f, .78f, .78f};
        for (int k = -1; k <= 1; k += 2)
            b.box(M::Stone, {k * W * .36f, yc, D * .5f - .04f + .002f}, {W * .09f, (y1 - y0) * .5f - .08f, .004f}, 6 + k);
        b.dye = {1, 1, 1};
        const float zf = D * .5f - .04f + .016f;
        b.box(M::Bronze, {0, y0 + .06f, zf}, {W * .5f - .12f, .008f, .004f}, 8);
        b.box(M::Bronze, {0, yc, zf}, {.012f, .13f, .004f}, 9);
        b.box(M::Bronze, {0, yc + .05f, zf}, {.07f, .012f, .004f}, 10);
    }
    b.collider({0, H * .5f, 0}, {W * .5f + .08f, H * .5f, D * .5f + .08f});
    b.socket("surface", {0, H + .008f, 0}, {0, 1, 0});
    b.socket("candle_left", {-(W * .5f - .2f), H + .008f, 0}, {0, 1, 0});
    b.socket("candle_right", {W * .5f - .2f, H + .008f, 0}, {0, 1, 0});
}

/// Free-standing iron bar partition with a gate frame, for prison cells (faces +Z).
void cellGrille(Builder& b) {
    const float W = b.v(2.2f, .1f), H = b.v(2.3f, .05f), post = .045f, r = .012f;
    for (float s : {-1.f, 1.f}) b.box(M::Iron, {s * (W * .5f - post), H * .5f, 0}, {post, H * .5f, post}, 1);
    b.box(M::Iron, {0, .03f, 0}, {W * .5f, .03f, .03f}, 2);
    b.box(M::Iron, {0, H - .04f, 0}, {W * .5f, .04f, .03f}, 3);
    const float span = W - 4.f * post;
    const int n = std::max(3, static_cast<int>(span / (b.detail == 2 ? .22f : .11f)));
    for (int i = 0; i <= n; ++i) {
        const float x = -span * .5f + span * i / static_cast<float>(n);
        b.cyl(M::Iron, {x, .06f, 0}, {x, H - .08f, 0}, r, r, b.rs(3), 10 + static_cast<unsigned>(i));
    }
    if (b.mid()) {
        b.box(M::Iron, {0, H * .55f, 0}, {W * .5f - 2.f * post, .025f, .025f}, 4);
        // Gate frame in the middle: two stiles, a top rail and a lock box.
        const float gx = .46f, gy0 = .06f, gy1 = H * .86f;
        for (float s : {-1.f, 1.f}) b.box(M::Iron, {s * gx, (gy0 + gy1) * .5f, .022f}, {.02f, (gy1 - gy0) * .5f, .014f}, 5);
        b.box(M::Iron, {0, gy1, .022f}, {gx + .02f, .02f, .014f}, 6);
        b.box(M::Iron, {gx - .09f, H * .45f, .05f}, {.05f, .07f, .02f}, 7);
    }
    if (b.fine()) {
        // Rivets where the bars cross the middle rail, hinges on the gate.
        for (int i = 0; i <= n; i += 2) {
            const float x = -span * .5f + span * i / static_cast<float>(n);
            b.stud(M::Iron, {x, H * .55f, .027f}, {0, 0, 1}, .011f, 20);
        }
        for (float y : {H * .25f, H * .7f}) b.box(M::Iron, {-.46f, y, .05f}, {.035f, .03f, .02f}, 8);
    }
    b.collider({0, H * .5f, 0}, {W * .5f, H * .5f, .05f});
    b.socket("opening", {0, 1.f, 0}, {0, 0, 1});
}

/// Wall fireplace with a raised hearth, hood and a log fire (back to the wall, faces +Z).
void hearth(Builder& b) {
    const float W = b.v(2.1f, .1f), D = b.v(.75f, .08f), H = b.v(2.3f, .05f);
    const float openW = W * .55f, openH = b.v(1.05f, .05f), jamb = (W - openW) * .5f, lintel = .25f, floorH = .22f;
    const float yL = floorH + openH, yTop = yL + lintel;
    b.box(M::Stone, {0, floorH * .5f, .05f}, {W * .5f + .1f, floorH * .5f, D * .5f + .1f}, 1);
    for (float s : {-1.f, 1.f})
        b.box(M::Stone, {s * (openW * .5f + jamb * .5f), (floorH + yTop) * .5f, 0}, {jamb * .5f, (yTop - floorH) * .5f, D * .5f}, 2);
    b.box(M::Stone, {0, yL + lintel * .5f, 0}, {openW * .5f + .01f, lintel * .5f, D * .5f}, 3);
    b.dye = {.45f, .43f, .42f};
    b.box(M::Stone, {0, (floorH + yL) * .5f, -D * .5f + .06f}, {openW * .5f, openH * .5f, .06f}, 4);
    b.dye = {1, 1, 1};
    // Tapered hood: side profile (z, y) extruded across the width.
    Frame side; side.x = {0, 0, 1}; side.y = {0, 1, 0}; side.z = {-1, 0, 0};
    b.prism(M::Stone, side, {{-D * .5f, yTop}, {D * .5f, yTop}, {-D * .5f + .3f, H}, {-D * .5f, H}}, W * .5f * .92f, 5);
    // Fire: charred logs, coals and flames.
    if (b.mid()) {
        b.dye = {.2f, .15f, .12f};
        for (float z : {-.1f, .1f}) b.cyl(M::Wood, {-.28f, floorH + .06f, z}, {.28f, floorH + .06f, z}, .06f, .06f, b.rs(2), 6);
        b.cyl(M::Wood, {-.26f, floorH + .17f, 0}, {.26f, floorH + .17f, 0}, .055f, .055f, b.rs(2), 7);
        b.dye = {1, 1, 1};
    }
    if (b.fine()) {
        for (int i = 0; i < 9; ++i) {
            const float x = -.3f + .6f * b.hashUnit(300 + i, 1), z = -.2f + .4f * b.hashUnit(300 + i, 2);
            b.dye = b.p.lit && b.hashUnit(300 + i, 3) < .5f ? Vec3{3.2f, 1.2f, .5f} : Vec3{.22f, .2f, .19f};
            b.box(M::Stone, {x, floorH + .015f, z}, {.04f, .02f, .035f}, 300 + i);
        }
        b.dye = {1, 1, 1};
        // Iron firedogs and a crane arm with a pot hook.
        for (float z : {-.17f, .17f}) {
            b.box(M::Iron, {-.34f, floorH + .09f, z}, {.012f, .09f, .012f}, 8);
            b.box(M::Iron, {.34f, floorH + .09f, z}, {.012f, .09f, .012f}, 8);
        }
        const float cx = -(openW * .5f - .06f);
        b.cyl(M::Iron, {cx, floorH, -D * .5f + .2f}, {cx, yL - .05f, -D * .5f + .2f}, .015f, .015f, b.rs(3), 9);
        b.cyl(M::Iron, {cx, yL - .18f, -D * .5f + .2f}, {0, yL - .18f, -D * .5f + .2f}, .012f, .012f, b.rs(3), 10);
        b.cyl(M::Iron, {0, yL - .18f, -D * .5f + .2f}, {0, yL - .5f, -D * .5f + .2f}, .006f, .006f, 5, 11);
        // Mantle ledge above the lintel.
        b.box(M::Stone, {0, yTop + .03f, D * .5f + .02f}, {W * .5f + .04f, .03f, .04f}, 12);
    }
    const int flames = b.fine() ? 3 : 1;
    for (int i = 0; i < flames; ++i)
        b.flame({(i - (flames - 1) * .5f) * .22f, floorH + (b.mid() ? .2f : .04f), 0}, .34f + .08f * b.p.variation * b.hashUnit(200 + i, 1));
    b.light({0, floorH + .55f, .05f}, 2.2f, 8.f);
    b.collider({0, H * .5f, .02f}, {W * .5f + .1f, H * .5f, D * .5f + .12f});
    b.socket("fuel", {0, floorH + .1f, 0}, {0, 1, 0});
    b.socket("light", {0, floorH + .55f, .05f}, {0, 1, 0});
}

/// Round chopping block (a log stump) with a cleaver stuck in the top.
void choppingBlock(Builder& b) {
    const float R = b.v(.26f, .1f), H = b.v(.62f, .08f);
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    if (b.fine()) o.wobble = .03f;
    b.lathe(M::Wood, at({}), {{R * 1.06f, 0}, {R, H * .12f}, {R * .96f, H * .85f}, {R, H - .012f}, {R * .98f, H}},
            b.rs() * (b.fine() ? 2 : 1), 1, o);
    // Worn, lighter chopping face on top.
    b.dye = {.78f, .64f, .5f};
    b.cyl(M::Wood, {0, H - .002f, 0}, {0, H + .004f, 0}, R * .92f, R * .92f, b.rs(), 2);
    b.dye = {1, 1, 1};
    if (b.mid()) {
        // Cleaver: wide blade, stuck in the face, wooden handle.
        b.box(M::Iron, {R * .45f, H + .02f, 0}, {.09f, .055f, .004f}, 3);
        b.cyl(M::Wood, {R * .45f + .1f, H + .045f, 0}, {R * .45f + .26f, H + .045f, 0}, .014f, .016f, b.rs(3), 4);
    }
    if (b.fine()) {
        b.torus(M::Iron, at({0, H * .18f, 0}), R * 1.01f, .006f, b.rs() * 2, 4, 5);
        b.torus(M::Wood, at({0, H + .004f, 0}), R * .45f, .003f, b.rs() * 2, 3, 6);
        b.torus(M::Wood, at({0, H + .004f, 0}), R * .7f, .003f, b.rs() * 2, 3, 7);
    }
    b.cylindrical = true;
    b.collider({0, H * .5f, 0}, {R, H * .5f, R});
    b.socket("surface", {0, H + .004f, 0}, {0, 1, 0});
}

/// Wall shackles: backboard with two chains and wrist cuffs (back at z = 0, mount on the wall).
void shackles(Builder& b) {
    const float W = b.v(.95f, .1f), H = b.v(1.5f, .06f), t = .045f;
    b.box(M::Wood, {0, H * .5f, t * .5f}, {W * .5f, H * .5f, t * .5f}, 1);
    if (b.mid()) for (float y : {.22f, H - .22f}) b.box(M::Iron, {0, y, t + .005f}, {W * .5f + .01f, .028f, .005f}, 2);
    const int links = b.fine() ? 7 : 5;
    for (float s : {-1.f, 1.f}) {
        const Vec3 top{s * W * .26f, H - .2f, t + .03f}, cuff{s * W * .34f, H - .86f, t + .07f};
        if (b.mid()) b.torus(M::Iron, at(top), .028f, .008f, b.rs(), 4, 3);
        if (b.fine()) {
            for (int i = 0; i < links; ++i) {
                const float f = (i + .5f) / links;
                const Vec3 q = lerp(top, cuff, f) + Vec3{0, 0, .02f * dm::sin(kPi * f)};
                b.torus(M::Iron, rotY(q, (i % 2) ? 0.f : kPi * .5f), .02f, .0045f, 8, 4, 4 + static_cast<unsigned>(i));
            }
        } else {
            b.cyl(M::Iron, top, cuff, .007f, .007f, b.rs(3), 4);
        }
        // Open wrist cuff hanging at the chain end.
        b.torus(M::Iron, at(cuff), .05f, .011f, b.rs(), b.mid() ? 5 : 4, 5);
        if (b.mid()) b.box(M::Iron, cuff + Vec3{0, .052f, 0}, {.016f, .014f, .014f}, 6);
    }
    b.collider({0, H * .5f, t * .5f}, {W * .5f, H * .5f, t * .5f + .06f});
    b.socket("wall", {0, H * .5f, 0}, {0, 0, 1});
}

/// Colours of coats of arms, chosen by `pick` 0..1.
Vec3 heraldic(float pick) {
    static const Vec3 all[] = {{.55f, .09f, .08f}, {.1f, .18f, .42f}, {.62f, .46f, .1f}, {.1f, .3f, .14f}, {.16f, .15f, .15f}};
    return all[static_cast<std::size_t>(pick * 4.99f)];
}

/// Heater shield in the frame's xy plane, faces +z; origin at its middle.
void shield(Builder& b, Frame f, float h, unsigned salt) {
    const float w = h * .38f;
    const std::vector<Vec2> outline{{0, -h * .5f}, {w * .72f, -h * .18f}, {w, h * .12f}, {w, h * .5f}, {-w, h * .5f}, {-w, h * .12f}, {-w * .72f, -h * .18f}};
    b.prism(M::Iron, f, outline, .018f, salt);
    std::vector<Vec2> field;
    for (const Vec2& q : outline) field.push_back({q.x * .88f, q.y * .9f + h * .005f});
    b.dye = heraldic(b.hashUnit(salt, 71));
    f.o = f.o + f.z * .012f;
    b.prism(M::Leather, f, field, .016f, salt + 1);
    b.dye = {1, 1, 1};
    if (b.fine()) { // a bend or a cross in another colour, and the boss
        f.o = f.o + f.z * .01f;
        b.dye = heraldic(b.hashUnit(salt, 72));
        b.obox(M::Leather, f, {w * .84f, h * .06f, .003f}, salt + 2);
        if (b.choice(salt, 73) < .5f) b.obox(M::Leather, f, {w * .14f, h * .34f, .003f}, salt + 3);
        b.dye = {1, 1, 1};
        b.lathe(M::Iron, {f.o, f.x, f.z, f.y * -1.f}, {{h * .07f, 0}, {h * .05f, .02f}, {0, .03f}}, b.rs(), salt + 4);
    }
}

/// Sword with its point at `tip`, blade along `up`.
void sword(Builder& b, Vec3 tip, Vec3 up, Vec3 side, float length, unsigned salt) {
    const float blade = length * .78f;
    b.beam(M::Iron, tip, tip + up * blade, .024f, .005f, salt, side);
    b.beam(M::Iron, tip + up * blade - side * .1f, tip + up * blade + side * .1f, .012f, .012f, salt + 1, up);
    b.cyl(M::Leather, tip + up * blade, tip + up * (length - .03f), .014f, .013f, b.rs(3), salt + 2);
    if (b.mid()) b.cyl(M::Bronze, tip + up * (length - .035f), tip + up * length, .024f, .02f, b.rs(2), salt + 3);
}

/// Rack against a wall (faces +Z): swords, spears and an axe standing side by side.
void weaponRack(Builder& b) {
    const float W = b.v(1.7f, .12f), H = b.v(1.15f, .06f), D = .34f;
    for (const float s : {-1.f, 1.f}) {
        b.beam(M::Wood, {s * W * .5f, 0, -D * .5f}, {s * W * .5f, H, -D * .5f}, .04f, .04f, 1);
        b.box(M::Wood, {s * W * .5f, .05f, 0}, {.04f, .05f, D * .5f}, 2);
        if (b.mid()) b.beam(M::Wood, {s * W * .5f, .1f, D * .4f}, {s * W * .5f, H * .6f, -D * .45f}, .025f, .025f, 3);
    }
    b.box(M::Wood, {0, .06f, D * .22f}, {W * .5f, .03f, .07f}, 4);
    for (const float y : {H * .62f, H - .04f}) b.box(M::Wood, {0, y, -D * .5f}, {W * .5f, .03f, .035f}, 5);
    const int count = b.detail == 2 ? 4 : 7;
    for (int i = 0; i < count; ++i) {
        const float x = (static_cast<float>(i) + .5f) / static_cast<float>(count) * (W - .2f) - (W - .2f) * .5f;
        const unsigned salt = 20u + static_cast<unsigned>(i) * 8u;
        const Vec3 foot{x, .09f, D * .2f}, up = fuhgl::math::normalize(Vec3{0, 1.f, -.3f});
        const float pick = b.choice(salt, 5);
        if (pick < .45f) sword(b, foot, up, {1, 0, 0}, 1.05f + .2f * b.choice(salt, 6), salt);
        else {
            const float len = pick < .8f ? 1.95f : 1.25f;
            b.cyl(M::Wood, foot, foot + up * len, .018f, .016f, b.rs(3), salt);
            if (pick < .8f) b.cyl(M::Iron, foot + up * len, foot + up * (len + .24f), .03f, .002f, b.rs(3), salt + 1); // spear
            else b.beam(M::Iron, foot + up * (len - .12f) + Vec3{.01f, 0, 0}, foot + up * (len - .12f) + Vec3{.2f, .02f, 0}, .012f, .11f, salt + 1, {0, 0, 1}); // axe
        }
    }
    b.collider({0, H * .5f, 0}, {W * .5f + .04f, H * .5f, D * .5f});
    b.socket("weapon", {0, H * .62f, D * .1f}, {0, 0, 1});
}

/// Plate armour on a wooden cross (faces +Z).
void armorStand(Builder& b) {
    const float H = b.v(1.72f, .05f), k = H / 1.72f;
    b.box(M::Wood, {0, .03f, 0}, {.26f, .03f, .04f}, 1);
    b.box(M::Wood, {0, .03f, 0}, {.04f, .03f, .26f}, 2);
    b.cyl(M::Wood, {0, .05f, 0}, {0, 1.5f * k, 0}, .03f, .025f, b.rs(3), 3);
    b.cyl(M::Wood, {-.27f, 1.34f * k, 0}, {.27f, 1.34f * k, 0}, .022f, .022f, b.rs(3), 4);
    b.lathe(M::Iron, at({0, .8f * k, 0}), {{.15f, 0}, {.17f, .12f}, {.215f, .34f}, {.2f, .5f}, {.1f, .58f}, {.07f, .6f}}, b.rs(), 5);
    b.lathe(M::Iron, at({0, .56f * k, 0}), {{.25f, 0}, {.22f, .12f}, {.16f, .26f}}, b.rs(), 6);
    b.lathe(M::Iron, at({0, 1.44f * k, 0}), {{.09f, 0}, {.115f, .06f}, {.12f, .15f}, {.09f, .24f}, {0, .29f}}, b.rs(), 7);
    if (b.mid()) {
        for (const float s : {-1.f, 1.f}) {
            b.lathe(M::Iron, at({s * .25f, 1.24f * k, 0}), {{.1f, 0}, {.115f, .06f}, {.08f, .13f}, {0, .16f}}, b.rs(1), 8);
            b.cyl(M::Iron, {s * .27f, 1.26f * k, 0}, {s * .29f, .9f * k, .03f}, .055f, .045f, b.rs(2), 9);
        }
        b.box(M::Leather, {0, .82f * k, 0}, {.185f, .025f, .185f}, 10);
    }
    if (b.fine()) {
        b.dye = {.12f, .12f, .12f};
        b.box(M::Iron, {0, 1.56f * k, .112f}, {.07f, .008f, .012f}, 11); // eye slit
        for (int i = 0; i < 4; ++i) b.box(M::Iron, {0, 1.52f * k - .018f * static_cast<float>(i), .114f}, {.004f, .005f, .008f}, 12);
        b.dye = heraldic(b.hashUnit(13, 7));
        b.tube(M::Cloth, {{0, 1.72f * k, 0}, {0, 1.86f * k, -.05f}, {0, 1.84f * k, -.17f}, {0, 1.7f * k, -.24f}}, {.02f, .035f, .03f, .008f}, 8, 13); // plume
        b.dye = {1, 1, 1};
    }
    b.collider({0, H * .5f, 0}, {.3f, H * .5f, .26f});
    b.socket("helmet", {0, 1.44f * k, 0}, {0, 1, 0});
}

/// Shield over two crossed swords for a wall; the back is at z = 0, the middle at half its height.
void shieldTrophy(Builder& b) {
    const float H = b.v(1.1f, .1f);
    for (const float s : {-1.f, 1.f}) {
        const Vec3 up = fuhgl::math::normalize(Vec3{s * .75f, 1.f, 0}), side{up.y, -up.x, 0};
        sword(b, Vec3{-s * H * .36f, .0135f, .025f + .012f * s}, up, side, H * 1.18f, s > 0 ? 1u : 6u);
    }
    shield(b, at({0, H * .52f, .06f}), H * .66f, 12);
    b.collider({0, H * .5f, .05f}, {H * .42f, H * .5f, .05f});
    b.socket("wall", {0, H * .5f, 0}, {0, 0, 1});
}

/// Straw man on a post to hit with a sword.
void trainingDummy(Builder& b) {
    const float H = b.v(1.75f, .05f);
    b.box(M::Wood, {0, .04f, 0}, {.34f, .04f, .05f}, 1);
    b.box(M::Wood, {0, .04f, 0}, {.05f, .04f, .34f}, 2);
    b.cyl(M::Wood, {0, .05f, 0}, {0, H - .3f, 0}, .045f, .04f, b.rs(2), 3);
    Builder::LatheOpts lumpy; lumpy.wobble = .07f; lumpy.capStart = lumpy.capEnd = true;
    b.lathe(M::Straw, at({0, H - .98f, 0}), {{.13f, 0}, {.2f, .12f}, {.21f, .35f}, {.15f, .52f}, {.07f, .57f}}, b.rs(), 4, lumpy);
    b.lathe(M::Cloth, at({0, H - .42f, 0}), {{.05f, 0}, {.12f, .08f}, {.13f, .2f}, {.08f, .33f}, {.03f, .37f}}, b.rs(), 5, lumpy);
    b.cyl(M::Wood, {-.55f, H - .56f, 0}, {.55f, H - .56f, 0}, .035f, .03f, b.rs(2), 6);
    if (b.mid()) for (const float y : {H - .78f, H - .6f}) b.torus(M::Rope, at({0, y, 0}), .2f, .014f, b.rs(), 5, 7);
    if (b.fine()) shield(b, at({.42f, H - .62f, .07f}), .5f, 20);
    b.collider({0, H * .5f, 0}, {.36f, H * .5f, .34f});
    b.socket("hit", {0, H - .65f, .2f}, {0, 0, 1});
}

/// Tall case of books and scrolls against a wall (faces +Z).
void bookcase(Builder& b) {
    const float W = b.v(1.5f, .12f), H = b.v(2.15f, .06f), D = .36f, t = .035f;
    for (const float s : {-1.f, 1.f}) b.box(M::Wood, {s * (W * .5f - t), H * .5f, 0}, {t, H * .5f, D * .5f}, 1);
    b.box(M::Wood, {0, H * .5f, -D * .5f + .012f}, {W * .5f - t, H * .5f, .012f}, 2);
    b.box(M::Wood, {0, H - .03f, 0}, {W * .5f + .04f, .03f, D * .5f + .03f}, 3);
    const int boards = 5;
    const float gap = (H - .16f) / static_cast<float>(boards);
    for (int row = 0; row < boards; ++row) {
        const float y = .08f + gap * static_cast<float>(row);
        b.box(M::Wood, {0, y, 0}, {W * .5f - t, .018f, D * .5f - .01f}, 4u + static_cast<unsigned>(row));
        if (!b.mid()) { // far away: one block of backs per board
            b.dye = {.36f, .2f, .13f};
            b.box(M::Leather, {0, y + gap * .4f, 0}, {W * .44f, gap * .36f, D * .34f}, 30u + static_cast<unsigned>(row));
            b.dye = {1, 1, 1};
            continue;
        }
        float x = -W * .5f + .1f;
        for (unsigned i = 0; x < W * .5f - .12f && i < 40; ++i) {
            const unsigned salt = 100u + static_cast<unsigned>(row) * 50u + i;
            if (b.choice(salt, 1) < .12f) { x += .1f + .16f * b.choice(salt, 2); continue; } // somebody took one
            const float thick = (b.fine() ? .022f : .045f) + .02f * b.choice(salt, 3), tall = gap * (.55f + .3f * b.hashUnit(salt, 4));
            const Vec3 colour = heraldic(b.hashUnit(salt, 5));
            b.dye = colour * .55f + Vec3{.2f, .13f, .08f};
            b.box(M::Leather, {x + thick, y + .018f + tall * .5f, .01f + .03f * b.hashUnit(salt, 6)}, {thick * .94f, tall * .5f, D * .32f}, salt);
            x += thick * 2.f;
        }
        b.dye = {1, 1, 1};
    }
    b.collider({0, H * .5f, 0}, {W * .5f + .04f, H * .5f, D * .5f + .03f});
    b.socket("book", {0, H * .5f, D * .4f}, {0, 0, 1});
}

/// Stone coffin with a lid that somebody has pushed aside a little; a cross on it.
void sarcophagus(Builder& b) {
    const float L = b.v(2.25f, .06f), W = b.v(.95f, .06f), H = b.v(.82f, .06f);
    const float askew = (b.hashUnit(3, 9) - .5f) * .16f;
    b.box(M::Stone, {0, .06f, 0}, {L * .5f + .08f, .06f, W * .5f + .08f}, 1);
    b.box(M::Stone, {0, (H - .1f) * .5f + .05f, 0}, {L * .5f - .03f, (H - .2f) * .5f, W * .5f - .03f}, 2);
    const Frame lid = rotY({0, H - .06f, askew * .4f}, askew);
    b.obox(M::Stone, lid, {L * .5f + .02f, .07f, W * .5f + .02f}, 3);
    if (b.mid()) {
        Frame ridge = lid; ridge.o = ridge.o + Vec3{0, .075f, 0};
        b.dye = {.86f, .85f, .82f};
        b.obox(M::Stone, ridge, {L * .36f, .02f, .05f}, 4);
        ridge.o = ridge.o + ridge.x * (L * .16f);
        b.obox(M::Stone, ridge, {.05f, .02f, W * .28f}, 5);
        b.dye = {1, 1, 1};
    }
    if (b.fine()) {
        b.dye = {.72f, .72f, .72f}; // blind arches along both sides
        for (const float s : {-1.f, 1.f})
            for (int i = 0; i < 4; ++i)
                b.box(M::Stone, {(static_cast<float>(i) - 1.5f) * L * .22f, H * .46f, s * (W * .5f - .028f)}, {L * .08f, H * .24f, .004f}, 6u + static_cast<unsigned>(i));
        b.dye = {1, 1, 1};
    }
    b.collider({0, H * .5f, 0}, {L * .5f + .08f, H * .5f, W * .5f + .08f});
    b.socket("lid", {0, H, 0}, {0, 1, 0});
}

/// Stone figure in a long robe on a plinth, leaning on a sword (faces +Z).
void statue(Builder& b) {
    const float H = b.v(2.5f, .06f), base = .5f, k = (H - base) / 2.f;
    b.box(M::Stone, {0, .08f, 0}, {.46f, .08f, .46f}, 1);
    b.box(M::Stone, {0, base * .5f + .06f, 0}, {.36f, base * .5f - .06f, .36f}, 2);
    b.box(M::Stone, {0, base - .03f, 0}, {.42f, .03f, .42f}, 3);
    b.dye = {.88f, .88f, .86f};
    Builder::LatheOpts robe; robe.folds = b.fine() ? .07f : 0.f; robe.capEnd = true;
    b.lathe(M::Stone, at({0, base, 0}), {{.32f * k, 0}, {.25f * k, .45f * k}, {.2f * k, .95f * k}, {.24f * k, 1.3f * k}, {.2f * k, 1.5f * k}, {.08f * k, 1.6f * k}}, b.rs(), 4, robe);
    b.lathe(M::Stone, at({0, base + 1.58f * k, .02f}), {{.07f * k, 0}, {.12f * k, .1f * k}, {.13f * k, .24f * k}, {.08f * k, .36f * k}, {0, .42f * k}}, b.rs(), 5); // hooded head
    for (const float s : {-1.f, 1.f}) {
        b.cyl(M::Stone, {s * .23f * k, base + 1.42f * k, 0}, {s * .25f * k, base + 1.05f * k, .13f * k}, .075f * k, .06f * k, b.rs(2), 6);
        if (b.mid()) b.cyl(M::Stone, {s * .25f * k, base + 1.05f * k, .13f * k}, {s * .03f, base + 1.02f * k, .3f * k}, .06f * k, .045f * k, b.rs(2), 7);
    }
    b.beam(M::Stone, {0, base + .02f, .31f * k}, {0, base + .92f * k, .31f * k}, .035f, .014f, 8);
    b.box(M::Stone, {0, base + .94f * k, .31f * k}, {.13f, .02f, .02f}, 9);
    b.dye = {1, 1, 1};
    b.collider({0, H * .5f, 0}, {.46f, H * .5f, .46f});
    b.socket("hands", {0, base + 1.02f * k, .3f * k}, {0, 0, 1});
}

void build(Builder& b, K kind) {
    switch (kind) {
    case K::TrestleTable: trestleTable(b); break;
    case K::Bench: bench(b); break;
    case K::Stool: stool(b); break;
    case K::Chair: chair(b); break;
    case K::Bed: bed(b); break;
    case K::Shelf: shelf(b); break;
    case K::PlankDoor: plankDoor(b); break;
    case K::ArchedDoor: archedDoor(b); break;
    case K::Trapdoor: trapdoor(b); break;
    case K::Portcullis: portcullis(b); break;
    case K::Hammer: hammer(b); break;
    case K::Axe: axe(b); break;
    case K::Pitchfork: pitchfork(b); break;
    case K::Shovel: shovel(b); break;
    case K::Anvil: anvil(b); break;
    case K::Barrel: barrel(b); break;
    case K::Chest: chest(b); break;
    case K::Crate: crate(b); break;
    case K::Bucket: bucket(b); break;
    case K::Sack: sack(b); break;
    case K::Candlestick: candlestick(b); break;
    case K::Lantern: lantern(b); break;
    case K::WallTorch: wallTorch(b); break;
    case K::Brazier: brazier(b); break;
    case K::Chandelier: chandelier(b); break;
    case K::Lectern: lectern(b); break;
    case K::Grindstone: grindstone(b); break;
    case K::Scythe: scythe(b); break;
    case K::Cauldron: cauldron(b); break;
    case K::PricketStand: pricketStand(b); break;
    case K::Altar: altar(b); break;
    case K::CellGrille: cellGrille(b); break;
    case K::Hearth: hearth(b); break;
    case K::ChoppingBlock: choppingBlock(b); break;
    case K::Shackles: shackles(b); break;
    case K::WeaponRack: weaponRack(b); break;
    case K::ArmorStand: armorStand(b); break;
    case K::ShieldTrophy: shieldTrophy(b); break;
    case K::TrainingDummy: trainingDummy(b); break;
    case K::Bookcase: bookcase(b); break;
    case K::Sarcophagus: sarcophagus(b); break;
    case K::Statue: statue(b); break;
    }
}

struct KindInfo { const char* name; MedievalPropFamily family; };
const KindInfo kKinds[kMedievalPropKindCount] = {
    {"trestle_table", MedievalPropFamily::Furniture}, {"bench", MedievalPropFamily::Furniture},
    {"stool", MedievalPropFamily::Furniture}, {"chair", MedievalPropFamily::Furniture},
    {"bed", MedievalPropFamily::Furniture}, {"shelf", MedievalPropFamily::Furniture},
    {"plank_door", MedievalPropFamily::Door}, {"arched_door", MedievalPropFamily::Door},
    {"trapdoor", MedievalPropFamily::Door}, {"portcullis", MedievalPropFamily::Door},
    {"hammer", MedievalPropFamily::Tool}, {"axe", MedievalPropFamily::Tool},
    {"pitchfork", MedievalPropFamily::Tool}, {"shovel", MedievalPropFamily::Tool},
    {"anvil", MedievalPropFamily::Tool},
    {"barrel", MedievalPropFamily::Container}, {"chest", MedievalPropFamily::Container},
    {"crate", MedievalPropFamily::Container}, {"bucket", MedievalPropFamily::Container},
    {"sack", MedievalPropFamily::Container},
    {"candlestick", MedievalPropFamily::Lighting}, {"lantern", MedievalPropFamily::Lighting},
    {"wall_torch", MedievalPropFamily::Lighting}, {"brazier", MedievalPropFamily::Lighting},
    {"chandelier", MedievalPropFamily::Lighting},
    {"lectern", MedievalPropFamily::Furniture}, {"grindstone", MedievalPropFamily::Tool},
    {"scythe", MedievalPropFamily::Tool}, {"cauldron", MedievalPropFamily::Container},
    {"pricket_stand", MedievalPropFamily::Lighting},
    {"altar", MedievalPropFamily::Furniture}, {"cell_grille", MedievalPropFamily::Furniture},
    {"hearth", MedievalPropFamily::Lighting}, {"chopping_block", MedievalPropFamily::Furniture},
    {"shackles", MedievalPropFamily::Tool},
    {"weapon_rack", MedievalPropFamily::Tool}, {"armor_stand", MedievalPropFamily::Tool},
    {"shield_trophy", MedievalPropFamily::Tool}, {"training_dummy", MedievalPropFamily::Tool},
    {"bookcase", MedievalPropFamily::Furniture}, {"sarcophagus", MedievalPropFamily::Furniture},
    {"statue", MedievalPropFamily::Furniture},
};
bool validKind(K kind) {
    const int i = static_cast<int>(kind);
    return i >= 0 && i < kMedievalPropKindCount;
}

} // namespace

const char* medievalPropKindName(MedievalPropKind kind) {
    return validKind(kind) ? kKinds[static_cast<int>(kind)].name : nullptr;
}
bool medievalPropKindFromName(const char* name, MedievalPropKind& out) {
    if (!name) return false;
    for (int i = 0; i < kMedievalPropKindCount; ++i)
        if (std::strcmp(kKinds[i].name, name) == 0) { out = static_cast<MedievalPropKind>(i); return true; }
    return false;
}
const char* medievalPropFamilyName(MedievalPropFamily family) { return propFamilyName(family); }
MedievalPropFamily medievalPropFamilyOf(MedievalPropKind kind) {
    return validKind(kind) ? kKinds[static_cast<int>(kind)].family : MedievalPropFamily::Furniture;
}
bool generateMedievalProp(const MedievalPropParams& p, MedievalPropData& out, std::string* error) {
    const PropBuildParams bp = buildParams(p);
    if (!validKind(p.kind) || !validBuildParams(bp)) return fail(error, "Invalid medieval prop parameters");
    MedievalPropData d;
    d.kind = p.kind;
    d.family = medievalPropFamilyOf(p.kind);
    d.id = std::string("medieval/") + medievalPropFamilyName(d.family) + "/" + medievalPropKindName(p.kind);
    if (!generateWith(bp, d, error, [&](Builder& b) { build(b, p.kind); })) return false;
    out = std::move(d);
    return true;
}

bool bakeMedievalProp(const MedievalPropData& prop, int lod, MeshData& out, int slot) {
    return bakeProp(prop, lod, out, slot);
}

} // namespace fuhglgraphics::procedural
