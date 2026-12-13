// PA-2c standalone modern props: furniture, doors, tools, containers and electric
// lighting. CPU only; geometry primitives in prop_builder_internal.hpp.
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
using K = ModernPropKind;

// Plastic and painted surfaces are tinted through the dye (base plastic is light grey).
const Vec3 kWhite{1.22f, 1.22f, 1.2f};
const Vec3 kBlack{.14f, .14f, .15f};
const Vec3 kGraphite{.38f, .39f, .42f};

/// Four-sided frustum (y up) from y0 to y0 + h with half sizes at the bottom and top.
/// `inward` flips every face (inside surface of an open tray).
void frustum(Builder& b, M m, Vec3 c, float h, Vec2 lo, Vec2 hi, unsigned salt, bool capBottom = true, bool capTop = true,
             bool inward = false) {
    const Vec3 col = b.color(m, salt);
    const Vec3 B[4] = {c + Vec3{-lo.x, 0, -lo.y}, c + Vec3{lo.x, 0, -lo.y}, c + Vec3{lo.x, 0, lo.y}, c + Vec3{-lo.x, 0, lo.y}};
    const Vec3 T[4] = {c + Vec3{-hi.x, h, -hi.y}, c + Vec3{hi.x, h, -hi.y}, c + Vec3{hi.x, h, hi.y}, c + Vec3{-hi.x, h, hi.y}};
    const Vec3 mid = c + Vec3{0, h * .5f, 0};
    for (int i = 0; i < 4; ++i) {
        const int j = (i + 1) % 4;
        Vec3 n = fuhgl::math::normalize(fuhgl::math::cross(B[j] - B[i], T[i] - B[i]));
        const Vec3 fc = (B[i] + B[j] + T[i] + T[j]) * .25f;
        if ((fuhgl::math::dot(n, fc - mid) < 0) != inward) n = n * -1.f;
        b.face(m, {B[i], B[j], T[j], T[i]}, n, col);
    }
    const float out = inward ? -1.f : 1.f;
    if (capBottom) b.face(m, {B[0], B[1], B[2], B[3]}, {0, -out, 0}, col);
    if (capTop) b.face(m, {T[0], T[1], T[2], T[3]}, {0, out, 0}, col);
}

float mixf(float a, float b, float t) { return a + (b - a) * t; }

// ---------------------------------------------------------------- furniture
void desk(Builder& b) {
    const float W = b.v(1.4f, .08f), D = b.v(.7f, .08f), H = b.v(.74f, .03f), t = .028f;
    b.box(M::Wood, {0, H - t * .5f, 0}, {W * .5f, t * .5f, D * .5f}, 1);
    if (b.fine()) {
        b.dye = kGraphite;
        b.box(M::Plastic, {0, H - t * .5f, D * .5f + .001f}, {W * .5f, t * .5f, .001f}, 2); // edge banding
        b.dye = {1, 1, 1};
    }
    // Steel sled legs: two uprights, a foot and a top rail per side.
    b.dye = kBlack;
    for (float sx : {-1.f, 1.f}) {
        const float x = sx * (W * .5f - .05f);
        for (float sz : {-1.f, 1.f}) b.box(M::Steel, {x, (H - t + .03f) * .5f, sz * (D * .5f - .06f)}, {.02f, (H - t - .03f) * .5f, .02f}, 3);
        b.box(M::Steel, {x, .02f, 0}, {.02f, .012f, D * .5f - .03f}, 3);
        b.box(M::Steel, {x, H - t - .015f, 0}, {.02f, .015f, D * .5f - .04f}, 3);
        if (b.mid()) for (float sz : {-1.f, 1.f}) {
            b.dye = {1, 1, 1};
            b.cyl(M::Rubber, {x, 0, sz * (D * .5f - .05f)}, {x, .008f, sz * (D * .5f - .05f)}, .014f, .014f, 8, 4);
            b.dye = kBlack;
        }
    }
    b.box(M::Steel, {0, H - t - .03f, -D * .5f + .08f}, {W * .5f - .07f, .02f, .01f}, 3);
    b.dye = kGraphite;
    if (b.mid()) b.box(M::Plastic, {0, H - .25f, -D * .5f + .07f}, {W * .5f - .08f, .16f, .006f}, 5); // modesty panel
    // Drawer pedestal with three drawers.
    const float px = W * .5f - .3f;
    b.dye = kWhite;
    b.box(M::Plastic, {px, (.05f + H - t - .03f) * .5f, .02f}, {.2f, (H - t - .08f) * .5f, D * .5f - .08f}, 6);
    if (b.mid()) for (int k = 0; k < 3; ++k) {
        const float y0 = .07f + k * (H - t - .12f) / 3.f, y1 = y0 + (H - t - .12f) / 3.f - .006f;
        b.box(M::Plastic, {px, (y0 + y1) * .5f, D * .5f - .06f}, {.195f, (y1 - y0) * .5f, .01f}, 7 + k);
        b.dye = {1, 1, 1};
        b.cyl(M::Aluminum, {px - .07f, y1 - .03f, D * .5f - .035f}, {px + .07f, y1 - .03f, D * .5f - .035f}, .006f, .006f, 8, 10);
        if (b.fine()) for (float s : {-1.f, 1.f}) b.cyl(M::Aluminum, {px + s * .06f, y1 - .03f, D * .5f - .05f}, {px + s * .06f, y1 - .03f, D * .5f - .035f}, .004f, .004f, 6, 10);
        b.dye = kWhite;
    }
    b.dye = {1, 1, 1};
    if (b.fine()) {
        b.stud(M::Aluminum, {px + .15f, H - t - .05f, D * .5f - .05f}, {0, 0, 1}, .008f, 11);
        // Cable grommet, a laptop, a mug and a notebook.
        b.dye = kBlack;
        b.torus(M::Plastic, at({-W * .5f + .2f, H, -D * .5f + .1f}), .03f, .004f, 12, 4, 12);
        b.dye = kGraphite;
        b.box(M::Aluminum, {-.1f, H + .008f, .05f}, {.17f, .008f, .12f}, 13);
        b.obox(M::Aluminum, rotX({-.1f, H + .016f + .11f * dm::cos(.35f), .05f - .12f - .11f * dm::sin(.35f)}, -.35f), {.17f, .11f, .005f}, 13);
        b.dye = kBlack;
        b.obox(M::Glass, rotX({-.1f, H + .016f + .11f * dm::cos(.35f), .05f - .12f - .11f * dm::sin(.35f) + .006f}, -.35f), {.155f, .095f, .001f}, 14);
        b.box(M::Plastic, {-.1f, H + .0165f, .07f}, {.14f, .0005f, .05f}, 15);
        b.dye = {1, 1, 1};
        b.lathe(M::Ceramic, at({.3f, H, .1f}), {{0, 0}, {.035f, 0}, {.04f, .01f}, {.04f, .09f}, {.035f, .09f}, {.035f, .015f}, {0, .015f}}, b.rs(), 16);
        b.torus(M::Ceramic, rotX({.34f, H + .05f, .1f}, kPi * .5f), .025f, .006f, 10, 5, 16, -kPi * .5f, kPi * .5f);
        b.dye = {.25f, .45f, .7f};
        b.obox(M::Cardboard, rotY({.35f, H + .006f, -.12f}, .3f), {.1f, .006f, .14f}, 17);
        b.dye = {1, 1, 1};
    }
    b.socket("surface", {0, H, 0}, {0, 1, 0});
    b.socket("seat", {0, .45f, D * .5f + .2f}, {0, 0, -1});
}

void officeChair(Builder& b) {
    const float Hs = b.v(.48f, .06f), Rb = b.v(.33f, .06f), W = .5f, D = .48f;
    const float hubY = .1f, wr = .025f;
    // Five-star base with casters.
    b.dye = kBlack;
    b.cyl(M::Plastic, {0, hubY - .03f, 0}, {0, hubY + .03f, 0}, .05f, .045f, b.rs(), 1);
    for (int k = 0; k < 5; ++k) {
        const float a = kTwoPi * k / 5.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        const Vec3 tip = d * Rb + Vec3{0, wr * 2.f + .03f, 0};
        b.beam(M::Plastic, d * .04f + Vec3{0, hubY, 0}, tip, .022f, .018f, 2, {0, 1, 0});
        if (b.mid()) b.box(M::Plastic, tip + Vec3{0, -.015f, 0}, {.022f, .018f, .022f}, 3);
        b.dye = {1, 1, 1};
        const Vec3 side{-d.z, 0, d.x};
        const int ws = b.detail == 2 ? 4 : 8;
        for (float s : {-1.f, 1.f}) {
            const Vec3 c = tip + d * .01f + side * (s * .012f) + Vec3{0, -tip.y + wr, 0};
            b.cyl(M::Rubber, c - side * .009f, c + side * .009f, wr, wr, ws, 4);
            if (b.fine()) b.cyl(M::Plastic, c + side * (s * .009f), c + side * (s * .011f), .012f, .012f, 8, 5);
        }
        b.dye = kBlack;
    }
    // Gas lift with a bellows cover, mechanism, seat.
    b.dye = {1, 1, 1};
    b.cyl(M::Steel, {0, hubY + .03f, 0}, {0, Hs - .06f, 0}, .018f, .018f, b.rs(2), 6);
    b.dye = kBlack;
    if (b.fine()) {
        std::vector<Vec2> bellows{{0, .022f}};
        for (int k = 1; k < 8; ++k) bellows.push_back({k / 8.f, k % 2 ? .03f : .024f});
        bellows.push_back({1, .024f});
        b.turned(M::Plastic, {0, hubY + .03f, 0}, {0, hubY + .2f, 0}, bellows, b.rs(), 7);
    }
    b.box(M::Plastic, {0, Hs - .065f, 0}, {.1f, .025f, .12f}, 8);
    b.dye = {1, 1, 1};
    if (b.mid()) {
        b.cyl(M::Steel, {.1f, Hs - .07f, .02f}, {.19f, Hs - .075f, .02f}, .005f, .005f, 6, 9);
        b.dye = kBlack;
        b.cyl(M::Plastic, {.19f, Hs - .075f, .02f}, {.215f, Hs - .075f, .02f}, .01f, .01f, 8, 9);
    }
    b.dye = kBlack;
    b.box(M::Plastic, {0, Hs - .035f, 0}, {W * .5f - .02f, .012f, D * .5f - .02f}, 10);
    b.bevel = 3;
    b.dye = {.45f, .5f, .62f};
    b.box(M::Cloth, {0, Hs - .0f, .01f}, {W * .5f, .03f, D * .5f}, 11);
    if (b.fine()) b.box(M::Cloth, {0, Hs + .028f, D * .5f - .03f}, {W * .5f - .02f, .008f, .03f}, 11); // waterfall edge
    b.bevel = 1;
    // Backrest: curved frame with mesh panel, lumbar pad and headrest.
    const float by0 = Hs + .1f, by1 = Hs + .62f, bz = -D * .5f - .02f;
    b.dye = kBlack;
    b.beam(M::Plastic, {0, Hs - .03f, -.08f}, {0, Hs - .03f, bz - .03f}, .03f, .012f, 12, {1, 0, 0});
    b.beam(M::Plastic, {0, Hs - .03f, bz - .03f}, {0, by0 + .05f, bz - .04f}, .03f, .012f, 12, {1, 0, 0});
    const int segs = b.fine() ? 7 : b.mid() ? 3 : 1;
    const float Rr = .6f, span = .46f / Rr;
    for (int i = 0; i < segs; ++i) {
        const float a = -span * .5f + span * (i + .5f) / segs;
        const Vec3 c{Rr * dm::sin(a), (by0 + by1) * .5f, bz + Rr - Rr * dm::cos(a) - Rr + .0f};
        const Vec3 cc{c.x, c.y, bz - (Rr - Rr * dm::cos(a))};
        b.dye = kBlack;
        b.obox(M::Plastic, rotY(cc + Vec3{0, 0, -.012f}, -a), {Rr * span / segs * .5f + .002f, (by1 - by0) * .5f, .008f}, 13);
        if (b.mid()) {
            b.dye = {.3f, .32f, .36f};
            b.obox(M::Cloth, rotY(cc + Vec3{0, 0, .002f}, -a), {Rr * span / segs * .5f, (by1 - by0) * .5f - .03f, .004f}, 14);
        }
    }
    if (b.fine()) {
        b.bevel = 3;
        b.dye = {.45f, .5f, .62f};
        b.box(M::Cloth, {0, by0 + .1f, bz + .02f}, {.17f, .05f, .02f}, 15);
        b.dye = kBlack;
        b.box(M::Plastic, {0, by1 + .1f, bz - .04f}, {.14f, .05f, .03f}, 16);
        b.bevel = 1;
        b.box(M::Plastic, {0, by1 + .03f, bz - .045f}, {.02f, .04f, .01f}, 16);
    }
    // Armrests on T-posts.
    b.dye = kBlack;
    for (float s : {-1.f, 1.f}) {
        b.beam(M::Plastic, {s * .14f, Hs - .05f, -.02f}, {s * (W * .5f + .02f), Hs - .04f, -.02f}, .02f, .025f, 17, {0, 0, 1});
        b.box(M::Plastic, {s * (W * .5f + .02f), Hs + .1f, -.02f}, {.018f, .14f, .025f}, 17);
        b.bevel = 2;
        b.box(M::Rubber, {s * (W * .5f + .02f), Hs + .25f, -.0f}, {.035f, .015f, .12f}, 18);
        b.bevel = 1;
    }
    b.dye = {1, 1, 1};
    b.socket("seat", {0, Hs + .04f, 0}, {0, 1, 0});
}

void sofa(Builder& b) {
    const float W = b.v(2.f, .08f), D = b.v(.9f, .06f), H = b.v(.82f, .04f), aw = .16f, legH = .12f;
    const Vec3 fabric{.62f + .1f * b.hashUnit(1), .6f, .58f + .15f * b.hashUnit(2)};
    // Tapered wooden legs.
    for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
        b.cyl(M::Wood, {sx * (W * .5f - .07f), 0, sz * (D * .5f - .07f)}, {sx * (W * .5f - .07f), legH, sz * (D * .5f - .07f)}, .015f, .022f, b.rs(3), 1);
    b.dye = fabric;
    b.bevel = 2;
    b.box(M::Cloth, {0, legH + .14f, 0}, {W * .5f, .14f, D * .5f}, 2);
    // Arms and back frame.
    for (float s : {-1.f, 1.f}) b.box(M::Cloth, {s * (W * .5f - aw * .5f), legH + .27f, 0}, {aw * .5f, .27f, D * .5f}, 3);
    b.box(M::Cloth, {0, legH + (H - legH) * .5f, -D * .5f + .08f}, {W * .5f - aw + .01f, (H - legH) * .5f, .08f}, 4);
    b.bevel = 3;
    const int cushions = b.detail == 2 ? 1 : 3;
    const float cw = (W - 2.f * aw) / cushions;
    for (int i = 0; i < cushions; ++i) {
        const float x = -W * .5f + aw + cw * (i + .5f);
        b.box(M::Cloth, {x, legH + .34f, .04f}, {cw * .5f - .004f, .065f, D * .5f - .1f}, 5 + i);
        if (b.mid()) {
            b.obox(M::Cloth, rotX({x, legH + .58f, -D * .5f + .2f}, -.18f), {cw * .5f - .006f, .17f, .07f}, 8 + i);
            if (b.fine()) {
                b.dye = fabric * .75f;
                for (int r = 0; r < 2; ++r) for (int c = 0; c < 2; ++c) {
                    const Frame f = rotX({x + (c - .5f) * cw * .4f, legH + .52f + r * .14f, -D * .5f + .2f + .08f}, -.18f);
                    b.stud(M::Cloth, f.point({0, 0, -.004f}), f.z, .009f, 11);
                }
                b.dye = fabric;
            }
        }
    }
    b.bevel = 1;
    if (b.fine()) {
        // Rolled arm tops, piping and two throw pillows.
        for (float s : {-1.f, 1.f})
            b.cyl(M::Cloth, {s * (W * .5f - aw * .5f), legH + .54f, -D * .5f}, {s * (W * .5f - aw * .5f), legH + .54f, D * .5f + .01f}, aw * .52f, aw * .52f, b.rs(), 12);
        b.dye = fabric * .6f;
        b.cyl(M::Cloth, {-W * .5f + aw, legH + .275f, D * .5f + .004f}, {W * .5f - aw, legH + .275f, D * .5f + .004f}, .006f, .006f, 6, 13);
        b.bevel = 3;
        b.dye = {.85f, .55f, .3f};
        b.obox(M::Cloth, rotZ({-W * .5f + aw + .2f, legH + .52f, -D * .5f + .3f}, .25f), {.17f, .17f, .05f}, 14);
        b.dye = {.35f, .45f, .55f};
        b.obox(M::Cloth, rotZ({W * .5f - aw - .2f, legH + .52f, -D * .5f + .3f}, -.2f), {.17f, .17f, .05f}, 15);
        b.bevel = 1;
    }
    b.dye = {1, 1, 1};
    b.socket("seat", {0, legH + .41f, .05f}, {0, 1, 0});
}

void bed(Builder& b) {
    const float W = b.v(1.6f, .08f), L = b.v(2.1f, .04f), Hh = b.v(1.05f, .06f), fh = .3f;
    // Platform frame on recessed block legs.
    for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
        b.box(M::Wood, {sx * (W * .5f - .12f), .04f, sz * (L * .5f - .15f)}, {.05f, .04f, .05f}, 1);
    b.box(M::Wood, {0, .08f + (fh - .08f) * .5f, .02f}, {W * .5f + .02f, (fh - .08f) * .5f, L * .5f}, 2);
    // Upholstered headboard with vertical channels.
    const Vec3 head{.55f, .55f, .58f};
    b.dye = head;
    b.box(M::Cloth, {0, Hh * .5f, -L * .5f - .02f}, {W * .5f + .05f, Hh * .5f, .04f}, 3);
    if (b.mid()) {
        b.bevel = 3;
        const int ch = b.fine() ? 9 : 4;
        for (int i = 0; i < ch; ++i)
            b.box(M::Cloth, {-W * .5f + W * (i + .5f) / ch, fh + (Hh - fh) * .5f + .02f, -L * .5f + .03f}, {W * .5f / ch - .004f, (Hh - fh) * .5f - .04f, .015f}, 4);
        b.bevel = 1;
    }
    // Mattress, duvet with a folded top edge, pillows and a throw.
    b.bevel = 3;
    b.dye = {1.3f, 1.3f, 1.28f};
    b.box(M::Cloth, {0, fh + .11f, .0f}, {W * .5f - .02f, .11f, L * .5f - .04f}, 5);
    const Vec3 duvet{.75f, .85f, 1.05f};
    b.dye = duvet;
    b.box(M::Cloth, {0, fh + .235f, .25f}, {W * .5f + .01f, .03f, L * .5f - .3f}, 6);
    if (b.mid()) {
        for (float s : {-1.f, 1.f}) b.box(M::Cloth, {s * (W * .5f + .015f), fh + .12f, .25f}, {.012f, .13f, L * .5f - .3f}, 7);
        b.box(M::Cloth, {0, fh + .12f, L * .5f - .035f}, {W * .5f + .01f, .13f, .012f}, 7);
        b.dye = {1.3f, 1.3f, 1.28f};
        b.box(M::Cloth, {0, fh + .26f, -L * .5f + .58f}, {W * .5f + .012f, .02f, .09f}, 8);
    }
    b.dye = {1.25f, 1.25f, 1.22f};
    for (float s : {-1.f, 1.f}) b.obox(M::Cloth, rotX({s * W * .24f, fh + .3f, -L * .5f + .26f}, -.35f), {W * .22f, .1f, .06f}, 9);
    if (b.fine()) {
        b.dye = {.45f, .5f, .6f};
        b.obox(M::Cloth, rotX({-W * .1f, fh + .32f, -L * .5f + .38f}, -.2f), {.2f, .12f, .05f}, 10);
        b.dye = {.85f, .62f, .3f};
        b.box(M::Cloth, {0, fh + .27f, L * .5f - .35f}, {W * .5f + .03f, .012f, .22f}, 11);
        for (float s : {-1.f, 1.f}) b.box(M::Cloth, {s * (W * .5f + .035f), fh + .16f, L * .5f - .35f}, {.006f, .11f, .22f}, 11);
    }
    b.bevel = 1;
    b.dye = {1, 1, 1};
    b.socket("lie", {0, fh + .3f, 0}, {0, 1, 0});
    b.socket("head", {0, fh + .35f, -L * .5f + .3f}, {0, 0, 1});
}

void bookcase(Builder& b) {
    const float W = b.v(.9f, .08f), D = b.v(.32f, .06f), H = b.v(1.9f, .05f);
    const int shelves = 5;
    b.dye = kBlack;
    for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f})
        b.box(M::Steel, {sx * (W * .5f - .01f), H * .5f, sz * (D * .5f - .01f)}, {.01f, H * .5f, .01f}, 1);
    for (float sx : {-1.f, 1.f}) {
        if (b.mid()) {
            b.beam(M::Steel, {sx * (W * .5f - .01f), .05f, -D * .5f + .01f}, {sx * (W * .5f - .01f), H - .05f, D * .5f - .01f}, .004f, .002f, 2, {1, 0, 0});
            b.beam(M::Steel, {sx * W * .48f, .1f, -D * .5f + .005f}, {-sx * W * .48f, H - .1f, -D * .5f + .005f}, .006f, .002f, 2, {0, 0, 1});
        }
    }
    b.dye = {1, 1, 1};
    for (int i = 0; i < shelves; ++i) {
        const float y = .04f + i * (H - .08f) / (shelves - 1);
        b.box(M::Wood, {0, y, 0}, {W * .5f, .015f, D * .5f}, 3 + i);
        if (i == shelves - 1) continue;
        const float top = y + .015f, gap = (H - .08f) / (shelves - 1) - .03f;
        if (b.fine()) {
            // Books with varied widths, heights and colors; a few leaning, one stack lying.
            float x = -W * .5f + .03f;
            const int n = 12;
            for (int k = 0; k < n; ++k) {
                const unsigned s = 100 + i * 32 + k;
                const float bw = .022f + .012f * (1.f + b.jit(s, 1)) * .5f + .006f, bh = gap * (.62f + .18f * (1.f + b.jit(s, 2)) * .5f);
                const float bd = D * .5f - .04f - .02f * (1.f + b.jit(s, 3)) * .5f;
                b.dye = Vec3{.35f + .9f * b.hashUnit(s, 4), .3f + .7f * b.hashUnit(s, 5), .3f + .8f * b.hashUnit(s, 6)} * .9f;
                if (k == n - 1) {
                    b.obox(M::Cloth, rotZ({x + bh * .35f, top + bw * 3.f, 0}, kPi * .5f - .35f), {bw, bh * .5f, bd}, s);
                } else if (i == 2 && k >= 8) {
                    b.box(M::Cardboard, {W * .5f - .16f, top + bw * (k - 8) * 1.6f + bw * .8f, 0}, {bh * .55f, bw * .8f, bd}, s);
                    continue;
                } else {
                    b.box(M::Cloth, {x + bw, top + bh * .5f, 0}, {bw, bh * .5f, bd}, s);
                    if (k % 3 == 0) {
                        b.dye = b.dye * 1.6f;
                        b.box(M::Cloth, {x + bw, top + bh * .8f, bd + .0005f}, {bw, .006f, .001f}, s);
                    }
                }
                x += 2.f * bw + .002f;
            }
            b.dye = {1, 1, 1};
            if (i == 3) b.lathe(M::Ceramic, at({W * .5f - .1f, top, 0}), {{0, 0}, {.03f, 0}, {.05f, .06f}, {.03f, .14f}, {.035f, .16f}, {.028f, .16f}, {.025f, .14f}, {0, .14f}}, b.rs(), 9);
        } else if (b.mid()) {
            for (int k = 0; k < 3; ++k) {
                b.dye = Vec3{.5f + .7f * b.hashUnit(100 + i * 4 + k, 4), .45f + .5f * b.hashUnit(100 + i * 4 + k, 5), .45f + .6f * b.hashUnit(100 + i * 4 + k, 6)} * .9f;
                b.box(M::Cloth, {-W * .5f + .03f + (k + .5f) * (W - .2f) / 3.f, top + gap * .38f, 0}, {(W - .2f) / 6.f - .01f, gap * .38f, D * .5f - .05f}, 100 + i * 4 + k);
            }
            b.dye = {1, 1, 1};
        }
    }
    b.socket("interaction", {0, H * .5f, D * .5f + .2f});
}

void barStool(Builder& b) {
    const float H = b.v(.74f, .06f), R = b.v(.19f, .08f);
    Builder::LatheOpts caps; caps.capStart = caps.capEnd = true;
    b.lathe(M::Steel, at({}), {{.21f, 0}, {.215f, .006f}, {.2f, .014f}, {.06f, .03f}, {.035f, .04f}}, b.rs(), 1, caps);
    b.cyl(M::Steel, {0, .03f, 0}, {0, H - .08f, 0}, .025f, .025f, b.rs(2), 2);
    if (b.mid()) {
        // Footrest ring on three spokes.
        b.torus(M::Steel, at({0, .3f, 0}), .19f, .011f, b.rs() * 2, b.fine() ? 6 : 4, 3);
        for (int k = 0; k < 3; ++k) {
            const float a = kTwoPi * k / 3.f;
            b.cyl(M::Steel, {0, .3f, 0}, {.19f * dm::cos(a), .3f, .19f * dm::sin(a)}, .008f, .008f, 6, 4);
        }
        b.dye = kBlack;
        b.cyl(M::Plastic, {0, .28f, 0}, {0, .32f, 0}, .035f, .035f, b.rs(2), 5);
        b.box(M::Plastic, {0, H - .07f, 0}, {.08f, .012f, .08f}, 6);
        b.cyl(M::Steel, {.06f, H - .075f, 0}, {.16f, H - .085f, 0}, .004f, .004f, 6, 7);
        b.cyl(M::Plastic, {.16f, H - .085f, 0}, {.185f, H - .085f, 0}, .009f, .009f, 8, 7);
    }
    b.dye = {.3f, .2f, .15f};
    b.lathe(M::Leather, at({0, H - .06f, 0}), b.fine()
        ? std::vector<Vec2>{{.02f, 0}, {R * .9f, .004f}, {R, .02f}, {R * 1.01f, .04f}, {R * .97f, .055f}, {R * .8f, .065f}, {0, .068f}}
        : std::vector<Vec2>{{.02f, 0}, {R, .02f}, {R, .05f}, {0, .065f}}, b.rs(), 8, caps);
    if (b.fine()) {
        b.dye = {.15f, .1f, .08f};
        b.torus(M::Leather, at({0, H - .06f + .041f, 0}), R * 1.01f, .0025f, b.rs() * 2, 4, 9);
    }
    b.dye = {1, 1, 1};
    b.cylindrical = true;
    b.socket("seat", {0, H + .01f, 0}, {0, 1, 0});
}

// ---------------------------------------------------------------- doors
/// Butt hinges along a leaf's hinge edge (local x = 0).
void buttHinges(Builder& b, float x, float H, float r) {
    for (float y : {.22f, H * .5f, H - .22f}) {
        b.cyl(M::Steel, {x + r, y - .05f, 0}, {x + r, y + .05f, 0}, r, r, 8, 30);
        if (b.fine()) b.stud(M::Steel, {x + r, y + .05f, 0}, {0, 1, 0}, r * .9f, 30);
    }
}
/// Lever handle with round rosette on a face (+z: face = 1), lever pointing towards -x.
void lever(Builder& b, Vec3 c, float face) {
    b.cyl(M::Aluminum, c, c + Vec3{0, 0, face * .01f}, .026f, .025f, b.rs(2), 40);
    b.cyl(M::Aluminum, c + Vec3{0, 0, face * .01f}, c + Vec3{0, 0, face * .055f}, .01f, .01f, b.rs(3), 41);
    b.turned(M::Aluminum, c + Vec3{.0f, 0, face * .055f}, c + Vec3{-.13f, 0, face * .06f}, {{0, .011f}, {.2f, .01f}, {.9f, .011f}, {1, .009f}}, b.rs(3), 41);
    if (b.fine()) {
        b.cyl(M::Aluminum, c + Vec3{0, -.08f, 0}, c + Vec3{0, -.08f, face * .008f}, .02f, .019f, b.rs(3), 42);
        b.dye = kBlack;
        b.box(M::Aluminum, c + Vec3{0, -.08f, face * .0085f}, {.003f, .009f, .0008f}, 43);
        b.dye = {1, 1, 1};
    }
}

void flushDoor(Builder& b) {
    const float W = b.v(.86f, .05f), H = b.v(2.01f, .02f), lt = .04f, fw = .07f, fd = .14f;
    b.parts[0].name = "frame";
    b.dye = kWhite;
    for (float s : {-1.f, 1.f}) {
        const float x = s * (W * .5f + fw * .5f);
        b.box(M::Plastic, {x, H * .5f, 0}, {fw * .5f, H * .5f, fd * .5f}, 1);
        b.collider({x, H * .5f, 0}, {fw * .5f, H * .5f, fd * .5f});
        if (b.mid()) for (float sz : {-1.f, 1.f}) b.box(M::Plastic, {x + s * .02f, H * .5f + .02f, sz * (fd * .5f + .006f)}, {fw * .5f + .02f, H * .5f + .02f, .006f}, 2);
    }
    b.box(M::Plastic, {0, H + fw * .5f, 0}, {W * .5f + fw, fw * .5f, fd * .5f}, 3);
    b.collider({0, H + fw * .5f, 0}, {W * .5f + fw, fw * .5f, fd * .5f});
    if (b.mid()) for (float sz : {-1.f, 1.f}) b.box(M::Plastic, {0, H + fw + .02f, sz * (fd * .5f + .006f)}, {W * .5f + fw + .04f, .03f, .006f}, 4);
    b.dye = {1, 1, 1};
    b.box(M::Aluminum, {0, .006f, 0}, {W * .5f, .006f, fd * .5f}, 5);
    if (b.fine()) {
        b.stud(M::Steel, {W * .5f + .002f, 1.05f, 0}, {-1, 0, 0}, .01f, 7); // strike plate dot
    }

    b.part("leaf", PropJoint::Hinge, {-W * .5f + .002f, 0, 0}, {0, 1, 0}, 0.f, 1.65f);
    const float x0 = -W * .5f + .002f, w = W - .006f;
    b.box(M::Wood, {x0 + w * .5f, .015f + (H - .02f) * .5f, 0}, {w * .5f, (H - .02f) * .5f, lt * .5f}, 10);
    b.collider({x0 + w * .5f, .015f + (H - .02f) * .5f, 0}, {w * .5f, (H - .02f) * .5f, lt * .5f + .02f});
    if (b.fine()) {
        // Lipping on the lock edge, kick plate and the lock case edge.
        b.dye = {.85f, .85f, .85f};
        b.box(M::Wood, {x0 + w - .002f, .015f + (H - .02f) * .5f, 0}, {.002f, (H - .02f) * .5f, lt * .5f + .0005f}, 11);
        b.dye = {1, 1, 1};
        b.box(M::Steel, {x0 + w * .5f, .14f, lt * .5f + .001f}, {w * .5f - .02f, .12f, .001f}, 12);
        b.box(M::Steel, {x0 + w + .0005f, 1.05f, 0}, {.001f, .12f, .011f}, 13);
    }
    buttHinges(b, x0 - .002f, H, .007f);
    if (b.mid()) for (float s : {-1.f, 1.f}) lever(b, {x0 + w - .07f, 1.05f, s * lt * .5f}, s);
    b.socket("handle_front", {x0 + w - .12f, 1.05f, lt * .5f + .08f});
    b.socket("handle_back", {x0 + w - .12f, 1.05f, -lt * .5f - .08f}, {0, 0, -1});
    b.socket("hinge", {-W * .5f, H * .5f, 0}, {0, 1, 0});
    b.socket("opening", {0, H * .5f, 0});
}

void glassDoor(Builder& b) {
    const float W = b.v(1.f, .05f), H = b.v(2.1f, .03f), fw = .06f, fd = .12f, lt = .05f, th = .45f;
    const Vec3 anod{.42f, .43f, .46f};
    b.parts[0].name = "frame";
    b.dye = anod;
    for (float s : {-1.f, 1.f}) {
        b.box(M::Aluminum, {s * (W * .5f + fw * .5f), (H + th) * .5f, 0}, {fw * .5f, (H + th) * .5f, fd * .5f}, 1);
        b.collider({s * (W * .5f + fw * .5f), (H + th) * .5f, 0}, {fw * .5f, (H + th) * .5f, fd * .5f});
    }
    b.box(M::Aluminum, {0, H + .03f, 0}, {W * .5f, .03f, fd * .5f}, 2);
    b.box(M::Aluminum, {0, H + th - .03f, 0}, {W * .5f, .03f, fd * .5f}, 2);
    b.collider({0, H + th * .5f, 0}, {W * .5f, th * .5f, fd * .5f});
    b.dye = {1, 1, 1};
    b.box(M::Glass, {0, H + th * .5f, 0}, {W * .5f, th * .5f - .06f, .004f}, 3); // transom light
    b.box(M::Steel, {0, .005f, 0}, {W * .5f + fw, .005f, fd * .5f + .02f}, 4);

    b.part("leaf", PropJoint::Hinge, {-W * .5f + .002f, 0, 0}, {0, 1, 0}, 0.f, 1.6f);
    const float x0 = -W * .5f + .002f, w = W - .006f, sw = .07f;
    b.dye = anod;
    for (float x : {x0 + sw * .5f, x0 + w - sw * .5f}) b.box(M::Aluminum, {x, .012f + (H - .015f) * .5f, 0}, {sw * .5f, (H - .015f) * .5f, lt * .5f}, 10);
    b.box(M::Aluminum, {x0 + w * .5f, .012f + .09f, 0}, {w * .5f - sw, .09f, lt * .5f}, 11);
    b.box(M::Aluminum, {x0 + w * .5f, H - .04f, 0}, {w * .5f - sw, .04f, lt * .5f}, 11);
    b.dye = {1, 1, 1};
    b.box(M::Glass, {x0 + w * .5f, (.2f + H - .08f) * .5f, 0}, {w * .5f - sw, (H - .08f - .2f) * .5f, .005f}, 12);
    b.collider({x0 + w * .5f, .012f + (H - .015f) * .5f, 0}, {w * .5f, (H - .015f) * .5f, lt * .5f + .03f});
    if (b.mid()) {
        // Push bar on standoffs, both faces; door closer at the top.
        for (float s : {-1.f, 1.f}) {
            b.cyl(M::Steel, {x0 + .12f, 1.05f, s * (lt * .5f + .055f)}, {x0 + w - .06f, 1.05f, s * (lt * .5f + .055f)}, .016f, .016f, b.rs(2), 13);
            for (float x : {x0 + .16f, x0 + w - .1f}) b.cyl(M::Steel, {x, 1.05f, s * lt * .5f}, {x, 1.05f, s * (lt * .5f + .055f)}, .01f, .01f, 8, 13);
        }
        b.dye = anod;
        b.box(M::Aluminum, {x0 + .3f, H - .05f, -lt * .5f - .03f}, {.15f, .03f, .03f}, 14);
        if (b.fine()) b.beam(M::Aluminum, {x0 + .4f, H - .03f, -lt * .5f - .05f}, {x0 + .6f, H - .02f, -lt * .5f - .07f}, .008f, .006f, 14, {0, 1, 0});
        b.dye = {1, 1, 1};
    }
    if (b.fine()) {
        b.dye = kBlack;
        b.box(M::Rubber, {x0 + w * .5f, .009f, 0}, {w * .5f - .01f, .004f, lt * .5f - .005f}, 15);
        b.dye = kWhite;
        b.box(M::Plastic, {x0 + w * .5f, 1.35f, .0055f}, {.06f, .02f, .0005f}, 16);
        b.dye = {.85f, .2f, .15f};
        b.box(M::Plastic, {x0 + w * .5f, 1.6f, .0055f}, {w * .5f - sw - .01f, .015f, .0005f}, 17); // safety marking strip
        b.dye = {1, 1, 1};
    }
    b.socket("handle_front", {x0 + w - .2f, 1.05f, lt * .5f + .1f});
    b.socket("handle_back", {x0 + w - .2f, 1.05f, -lt * .5f - .1f}, {0, 0, -1});
    b.socket("hinge", {-W * .5f, H * .5f, 0}, {0, 1, 0});
    b.socket("opening", {0, H * .5f, 0});
}

void slidingDoor(Builder& b) {
    const float W = b.v(1.f, .05f), H = b.v(2.1f, .03f), wt = .2f, lt = .04f;
    const Vec3 concrete{.92f, .95f, .98f};
    b.parts[0].name = "frame";
    // Wall pieces: left, right (the leaf parks in front of it) and a lintel.
    b.dye = concrete;
    b.box(M::Stone, {-W * .5f - .2f, (H + .4f) * .5f, 0}, {.2f, (H + .4f) * .5f, wt * .5f}, 1);
    b.collider({-W * .5f - .2f, (H + .4f) * .5f, 0}, {.2f, (H + .4f) * .5f, wt * .5f});
    b.box(M::Stone, {W * .5f + W * .5f + .1f, (H + .4f) * .5f, 0}, {W * .5f + .1f, (H + .4f) * .5f, wt * .5f}, 2);
    b.collider({W + .1f, (H + .4f) * .5f, 0}, {W * .5f + .1f, (H + .4f) * .5f, wt * .5f});
    b.box(M::Stone, {0, H + .2f, 0}, {W * .5f, .2f, wt * .5f}, 3);
    b.collider({0, H + .2f, 0}, {W * .5f, .2f, wt * .5f});
    b.dye = {1, 1, 1};
    if (b.fine()) {
        // Formwork tie holes in the concrete.
        b.dye = {.35f, .35f, .36f};
        for (float x : {-W * .5f - .2f, W * .9f, W * 1.6f}) for (float y : {.5f, 1.5f})
            b.cyl(M::Stone, {x, y, wt * .5f - .002f}, {x, y, wt * .5f + .001f}, .012f, .012f, 8, 4);
        b.dye = {1, 1, 1};
    }
    // Flat steel track with spacers on the wall face, floor guide.
    const float tz = wt * .5f + .03f, ty = H + .12f;
    b.dye = kBlack;
    b.box(M::Steel, {W * .5f, ty, tz}, {W + .25f, .02f, .004f}, 5);
    if (b.mid()) for (int k = 0; k < 5; ++k) {
        const float x = -W * .5f - .2f + k * (2.f * W + .4f) / 4.f;
        b.cyl(M::Steel, {x, ty, wt * .5f}, {x, ty, tz}, .012f, .012f, 8, 6);
        if (b.fine()) b.stud(M::Steel, {x, ty, tz + .004f}, {0, 0, 1}, .01f, 6);
    }
    for (float x : {-W * .5f - .27f, W * 1.5f + .27f}) b.box(M::Steel, {x, ty + .03f, tz + .01f}, {.012f, .02f, .02f}, 7);
    b.box(M::Steel, {W * .5f + .1f, .02f, tz + .035f}, {.03f, .02f, .03f}, 8);
    b.dye = {1, 1, 1};

    b.part("leaf", PropJoint::Slide, {0, 0, 0}, {1, 0, 0}, 0.f, W + .05f);
    const float lw = W * .5f + .08f, lz = tz + .035f, ly0 = .015f, ly1 = H + .05f;
    const int planks = b.detail == 2 ? 1 : 7;
    for (int i = 0; i < planks; ++i) {
        const float pw = 2.f * lw / planks;
        b.box(M::Wood, {-lw + pw * (i + .5f), (ly0 + ly1) * .5f, lz + (b.fine() ? .002f * b.jit(20 + i) : 0.f)}, {pw * .5f - (b.fine() ? .002f : 0.f), (ly1 - ly0) * .5f, lt * .5f}, 20 + i);
    }
    b.collider({0, (ly0 + ly1) * .5f, lz}, {lw, (ly1 - ly0) * .5f, lt * .5f + .02f});
    b.dye = kBlack;
    if (b.mid()) {
        // Black steel Z-brace, hangers with rollers, a bar pull.
        const float fz = lz + lt * .5f + .003f;
        for (float y : {ly0 + .12f, ly1 - .12f}) b.box(M::Steel, {0, y, fz}, {lw - .02f, .03f, .003f}, 30);
        b.beam(M::Steel, {-lw + .05f, ly0 + .15f, fz}, {lw - .05f, ly1 - .15f, fz}, .03f, .003f, 30, {0, 0, 1});
        if (b.fine()) for (float y : {ly0 + .12f, ly1 - .12f}) for (int k = 0; k < 6; ++k)
            b.stud(M::Steel, {-lw + .08f + k * (2.f * lw - .16f) / 5.f, y, fz + .003f}, {0, 0, 1}, .007f, 31);
        for (float s : {-1.f, 1.f}) {
            const float x = s * (lw - .15f);
            b.box(M::Steel, {x, (ly1 - .05f + ty) * .5f, lz + lt * .5f + .004f}, {.025f, (ty - ly1 + .05f) * .5f + .01f, .004f}, 32);
            b.cyl(M::Steel, {x, ty + .045f, tz + .004f}, {x, ty + .045f, lz + lt * .5f + .008f}, .045f, .045f, b.rs(2), 33);
            if (b.fine()) b.stud(M::Steel, {x, ty + .045f, lz + lt * .5f + .008f}, {0, 0, 1}, .012f, 33);
        }
        b.cyl(M::Steel, {lw - .12f, 1.f, fz}, {lw - .12f, 1.f, fz + .05f}, .01f, .01f, 8, 34);
        b.cyl(M::Steel, {lw - .12f, 1.3f, fz}, {lw - .12f, 1.3f, fz + .05f}, .01f, .01f, 8, 34);
        b.cyl(M::Steel, {lw - .12f, .97f, fz + .05f}, {lw - .12f, 1.33f, fz + .05f}, .014f, .014f, b.rs(2), 34);
    }
    b.dye = {1, 1, 1};
    b.socket("handle_front", {lw - .12f, 1.15f, lz + .12f});
    b.socket("track", {W * .5f, ty, tz}, {1, 0, 0});
    b.socket("opening", {0, H * .5f, 0});
}

void floorHatch(Builder& b) {
    const float W = b.v(.8f, .08f), D = b.v(.8f, .08f), fh = .03f, fw = .05f;
    b.parts[0].name = "frame";
    for (float s : {-1.f, 1.f}) {
        b.box(M::Steel, {s * (W * .5f + fw * .5f), fh * .5f, 0}, {fw * .5f, fh * .5f, D * .5f + fw}, 1);
        b.box(M::Steel, {0, fh * .5f, s * (D * .5f + fw * .5f)}, {W * .5f, fh * .5f, fw * .5f}, 2);
        b.collider({s * (W * .5f + fw * .5f), fh * .5f, 0}, {fw * .5f, fh * .5f, D * .5f + fw});
    }
    if (b.fine()) {
        // Yellow/black hazard striping on the frame.
        b.bevel = 0;
        for (int k = 0; k < 16; ++k) {
            b.dye = k % 2 ? kBlack : Vec3{1.25f, 1.05f, .15f};
            const float t = -W * .5f - fw + (k + .5f) * (W + 2.f * fw) / 16.f;
            b.box(M::Plastic, {t, fh + .0007f, D * .5f + fw * .5f}, {(W + 2.f * fw) / 32.f, .0007f, fw * .5f - .004f}, 3);
            b.box(M::Plastic, {t, fh + .0007f, -D * .5f - fw * .5f}, {(W + 2.f * fw) / 32.f, .0007f, fw * .5f - .004f}, 3);
        }
        b.bevel = 1;
        b.dye = {1, 1, 1};
    }
    b.part("lid", PropJoint::Hinge, {0, fh, -D * .5f}, {-1, 0, 0}, 0.f, 1.75f);
    b.box(M::Steel, {0, fh + .006f, 0}, {W * .5f - .003f, .006f, D * .5f - .003f}, 10);
    b.collider({0, fh + .006f, 0}, {W * .5f, .012f, D * .5f});
    if (b.fine()) {
        // Checker plate: raised lozenges in alternating directions.
        Frame ff; ff.x = {1, 0, 0}; ff.y = {0, 0, -1}; ff.z = {0, 1, 0};
        const int n = 9;
        for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) {
            const float x = -W * .5f + (i + .5f) * W / n, z = -D * .5f + (j + .5f) * D / n;
            ff.o = {x, fh + .0135f, z};
            const float a = (i + j) % 2 ? .7854f : -.7854f;
            const float c = dm::cos(a), s = dm::sin(a);
            Poly p;
            for (Vec2 q : {Vec2{-.025f, 0}, Vec2{0, -.004f}, Vec2{.025f, 0}, Vec2{0, .004f}}) p.push_back({q.x * c - q.y * s, q.x * s + q.y * c});
            b.prism(M::Steel, ff, p, .0015f, 11);
        }
    }
    if (b.mid()) {
        // Recessed lift ring, hinges, gas strut.
        b.dye = kBlack;
        b.box(M::Steel, {0, fh + .0125f, D * .3f}, {.06f, .0005f, .04f}, 12);
        b.dye = {1, 1, 1};
        b.torus(M::Steel, at({0, fh + .016f, D * .3f}), .035f, .004f, b.rs(), 4, 13);
        for (float s : {-1.f, 1.f}) b.cyl(M::Steel, {s * W * .3f - .04f, fh + .006f, -D * .5f - .004f}, {s * W * .3f + .04f, fh + .006f, -D * .5f - .004f}, .01f, .01f, 8, 14);
        b.dye = kBlack;
        if (b.fine()) b.cyl(M::Steel, {W * .5f - .06f, fh - .002f, -D * .3f}, {W * .5f - .06f, fh - .002f, D * .1f}, .012f, .012f, 8, 15);
        b.dye = {1, 1, 1};
    }
    b.socket("handle", {0, fh + .05f, D * .3f}, {0, 1, 0});
    b.socket("opening", {0, 0, 0}, {0, -1, 0});
}

// ---------------------------------------------------------------- tools (lying along +X)
void clawHammer(Builder& b) {
    const float Lh = b.v(.33f, .06f), hz = b.v(.06f, .1f), r = .016f, cy = r * 1.1f;
    // Fibreglass handle with a moulded rubber grip.
    b.dye = {1.25f, 1.08f, .3f};
    b.cyl(M::Plastic, {-Lh * .5f + .1f, cy, 0}, {Lh * .5f, cy, 0}, r * .85f, r * .75f, b.rs(2), 1);
    b.dye = kBlack;
    std::vector<Vec2> grip{{0, r}};
    if (b.fine()) for (int k = 1; k < 12; ++k) grip.push_back({k / 12.f, k % 2 ? r * 1.06f : r * .97f});
    grip.push_back({.97f, r * 1.1f}); grip.push_back({1, r * .9f});
    b.turned(M::Rubber, {-Lh * .5f + .12f, cy, 0}, {-Lh * .5f, cy, 0}, grip, b.rs(2), 2);
    b.dye = {1, 1, 1};
    // Forged steel head: polished face, neck, eye and split curved claw.
    const float x = Lh * .5f;
    b.box(M::Steel, {x, .022f, hz * .1f}, {.018f, .022f, .035f}, 3);
    b.turned(M::Steel, {x, .022f, .03f}, {x, .022f, hz + .02f}, b.mid() ? std::vector<Vec2>{{0, .016f}, {.5f, .013f}, {.8f, .016f}, {.9f, .018f}, {1, .017f}}
                                                                        : std::vector<Vec2>{{0, .016f}, {1, .016f}}, b.rs(2), 4);
    if (b.fine()) {
        b.dye = {1.5f, 1.5f, 1.55f};
        b.cyl(M::Steel, {x, .022f, hz + .02f}, {x, .022f, hz + .022f}, .016f, .015f, b.rs(2), 5);
        b.dye = {1, 1, 1};
        for (float s : {-1.f, 1.f}) {
            std::vector<Vec3> pts;
            for (int i = 0; i <= 7; ++i) {
                const float t = i / 7.f;
                pts.push_back({x + s * .008f, .022f + .01f * t - .01f * t * t, -.03f - .07f * t});
            }
            b.tube(M::Steel, pts, {.012f, .011f, .01f, .009f, .007f, .005f, .003f, .0015f}, 6, 6);
        }
        b.dye = kBlack;
        b.box(M::Plastic, {x, .046f, 0}, {.012f, .002f, .02f}, 7);
        b.dye = {1, 1, 1};
    } else if (b.mid()) {
        b.box(M::Steel, {x, .022f, -.06f}, {.012f, .01f, .03f}, 6);
    }
    b.socket("grip", {-Lh * .35f, cy, 0}, {1, 0, 0});
    b.socket("strike", {x, .022f, hz + .022f});
}

void wrench(Builder& b) {
    const float L = b.v(.22f, .1f), j = b.v(.019f, .1f), t = .005f;
    Frame ff; ff.o = {0, t, 0}; ff.x = {1, 0, 0}; ff.y = {0, 0, -1}; ff.z = {0, 1, 0};
    // Shaft with a recessed centre.
    b.prism(M::Steel, ff, {{-L * .4f, -.009f}, {L * .4f, -.007f}, {L * .4f, .007f}, {-L * .4f, .009f}}, t, 1);
    if (b.fine()) {
        b.dye = {.7f, .7f, .72f};
        b.box(M::Steel, {0, t * 2.f + .0003f, 0}, {L * .3f, .0003f, .004f}, 2);
        b.dye = kBlack;
        for (int k = 0; k < 2; ++k) b.box(M::Steel, {-L * .15f + k * .01f, t * 2.f + .0006f, 0}, {.003f, .0003f, .0025f}, 3);
        b.dye = {1, 1, 1};
    }
    // Open end: two jaws around a slot, tilted 15 degrees.
    Frame jf = ff; jf.o = {L * .5f, t, 0};
    const float c = dm::cos(.26f), s = dm::sin(.26f);
    auto rot = [&](Vec2 q) { return Vec2{q.x * c - q.y * s, q.x * s + q.y * c}; };
    b.prism(M::Steel, jf, {rot({-.03f, -.012f}), rot({.0f, -j - .01f}), rot({.02f, -j - .008f}), rot({.022f, -j * .55f}), rot({-.01f, -j * .5f})}, t, 4);
    b.prism(M::Steel, jf, {rot({-.01f, j * .5f}), rot({.022f, j * .55f}), rot({.02f, j + .008f}), rot({.0f, j + .01f}), rot({-.03f, .012f})}, t, 4);
    b.prism(M::Steel, jf, {rot({-.04f, -.01f}), rot({-.01f, -j * .5f}), rot({-.01f, j * .5f}), rot({-.04f, .01f})}, t, 4);
    // Ring end.
    const int ms = b.fine() ? 20 : b.mid() ? 10 : 6;
    b.torus(M::Steel, at({-L * .5f, t, 0}), .016f, t, ms, b.detail == 2 ? 4 : 8, 5);
    b.box(M::Steel, {-L * .5f + .02f, t, 0}, {.01f, t, .008f}, 5);
    b.socket("grip", {0, t, 0}, {1, 0, 0});
    b.socket("jaw", {L * .5f + .02f, t, 0});
}

void screwdriver(Builder& b) {
    const float Lh = b.v(.11f, .08f), Ls = b.v(.12f, .1f), r = .016f, cy = r + .0017f;
    b.dye = {1.1f, .25f, .2f};
    b.turned(M::Plastic, {-Lh, cy, 0}, {0, cy, 0}, b.mid() ? std::vector<Vec2>{{0, r * .7f}, {.06f, r * .95f}, {.5f, r}, {.85f, r * .9f}, {.95f, r * .6f}, {1, r * .45f}}
                                                         : std::vector<Vec2>{{0, r}, {1, r * .6f}}, b.rs(2), 1);
    if (b.fine()) {
        b.dye = kBlack;
        for (int k = 0; k < 6; ++k) {
            const float a = kTwoPi * k / 6.f;
            const Vec3 d{0, dm::cos(a), dm::sin(a)};
            b.beam(M::Rubber, Vec3{-Lh * .9f, cy, 0} + d * (r * .98f), Vec3{-Lh * .2f, cy, 0} + d * (r * .95f), .0035f, .002f, 2, Vec3{0, -d.z, d.y});
        }
        b.torus(M::Plastic, rotZ({-Lh * .97f, cy, 0}, kPi * .5f), r * .5f, .002f, 10, 4, 3);
    }
    b.dye = {1, 1, 1};
    b.cyl(M::Steel, {0, cy, 0}, {Ls, cy, 0}, .0035f, .0035f, b.mid() ? 8 : 5, 5);
    if (b.mid()) {
        b.dye = kBlack;
        b.prism(M::Steel, Frame{{Ls, cy, 0}, {1, 0, 0}, {0, 0, -1}, {0, 1, 0}}, {{0, -.0035f}, {.012f, -.0028f}, {.012f, .0028f}, {0, .0035f}}, .0015f, 6);
        b.dye = {1, 1, 1};
    }
    b.socket("grip", {-Lh * .5f, cy, 0}, {1, 0, 0});
    b.socket("tip", {Ls + .012f, cy, 0});
}

void cordlessDrill(Builder& b) {
    const float s = b.v(1.f, .06f);
    const Vec3 body{.25f, .85f, .8f};
    // Battery pack the drill stands on.
    b.dye = kBlack;
    b.box(M::Plastic, {0, .04f * s, .0f}, {.05f * s, .04f * s, .075f * s}, 1);
    if (b.mid()) {
        b.dye = body;
        b.box(M::Plastic, {0, .085f * s, .0f}, {.045f * s, .007f * s, .07f * s}, 2);
        if (b.fine()) {
            b.dye = kWhite;
            for (int k = 0; k < 3; ++k) b.box(M::Plastic, {.0f, .05f * s, .0752f * s}, {.02f * s - k * .002f * s, .004f * s, .0005f}, 3);
            for (int k = 0; k < 3; ++k) b.box(M::Plastic, {-.02f * s + k * .01f * s, .065f * s, .0755f * s}, {.003f * s, .002f * s, .0005f}, 4);
        }
    }
    // Grip: angled, rubber overmould front and back, trigger.
    b.dye = body;
    const Frame grip = rotX({0, .2f * s, -.01f * s}, .2f);
    b.obox(M::Plastic, grip, {.028f * s, .1f * s, .032f * s}, 5);
    b.dye = kBlack;
    if (b.mid()) {
        b.obox(M::Rubber, Frame{grip.point({0, 0, -.033f * s}), grip.x, grip.y, grip.z}, {.024f * s, .085f * s, .005f * s}, 6);
        b.obox(M::Plastic, Frame{grip.point({0, .07f * s, .035f * s}), grip.x, grip.y, grip.z}, {.012f * s, .02f * s, .01f * s}, 7);
    }
    // Motor housing along +z with vents, then chuck and bit.
    b.dye = body;
    const float hy = .33f * s;
    b.turned(M::Plastic, {0, hy, -.07f * s}, {0, hy, .08f * s}, b.mid() ? std::vector<Vec2>{{0, .025f * s}, {.1f, .036f * s}, {.6f, .04f * s}, {.85f, .036f * s}, {1, .03f * s}}
                                                                       : std::vector<Vec2>{{0, .035f * s}, {1, .035f * s}}, b.rs(), 8);
    if (b.fine()) {
        b.dye = kBlack;
        for (int k = 0; k < 5; ++k) for (float sx : {-1.f, 1.f})
            b.box(M::Plastic, {sx * .039f * s, hy + .004f * s, -.055f * s + k * .009f * s}, {.002f * s, .015f * s, .002f * s}, 9);
        b.box(M::Plastic, {0, hy + .03f * s, -.03f * s}, {.008f * s, .012f * s, .006f * s}, 10); // direction switch
        b.dye = kWhite;
        b.box(M::Plastic, {.0395f * s, hy - .012f * s, .03f * s}, {.0008f, .006f * s, .025f * s}, 11);
    }
    b.dye = {1, 1, 1};
    std::vector<Vec2> chuck{{0, .02f * s}};
    if (b.fine()) for (int k = 1; k < 10; ++k) chuck.push_back({k / 10.f, k % 2 ? .023f * s : .02f * s});
    chuck.push_back({.9f, .02f * s}); chuck.push_back({1, .012f * s});
    b.dye = kBlack;
    b.turned(M::Plastic, {0, hy, .08f * s}, {0, hy, .12f * s}, chuck, b.rs(2), 12);
    b.dye = {1, 1, 1};
    b.cyl(M::Steel, {0, hy, .12f * s}, {0, hy, .132f * s}, .012f * s, .009f * s, b.rs(2), 13);
    if (b.fine()) {
        std::vector<Vec3> flute;
        for (int i = 0; i <= 24; ++i) {
            const float t = i / 24.f, a = kTwoPi * 4.f * t;
            flute.push_back({.0025f * s * dm::cos(a), hy + .0025f * s * dm::sin(a), .132f * s + .07f * s * t});
        }
        b.cyl(M::Steel, {0, hy, .132f * s}, {0, hy, .2f * s}, .003f * s, .003f * s, 6, 14);
        b.tube(M::Steel, flute, {.0015f * s}, 4, 14);
    } else {
        b.cyl(M::Steel, {0, hy, .132f * s}, {0, hy, .2f * s}, .004f * s, .003f * s, 4, 14);
    }
    b.socket("grip", grip.o, {0, 1, 0});
    b.socket("tip", {0, hy, .2f * s});
}

void stepLadder(Builder& b) {
    const float H = b.v(1.25f, .08f), W = b.v(.46f, .06f), spread = .65f;
    const int steps = 4;
    const float zf = spread * .5f, zb = -spread * .5f;
    // Front rails, rear legs (aluminum), rubber feet.
    for (float sx : {-1.f, 1.f}) {
        const float x = sx * (W * .5f);
        b.beam(M::Aluminum, {x, .04f, zf}, {x * .9f, H - .04f, .06f}, .012f, .035f, 1, {1, 0, 0});
        b.beam(M::Aluminum, {x, .04f, zb}, {x * .9f, H - .1f, -.04f}, .012f, .022f, 2, {1, 0, 0});
        b.dye = kBlack;
        b.box(M::Rubber, {x, .02f, zf}, {.018f, .02f, .04f}, 3);
        b.box(M::Rubber, {x, .02f, zb}, {.018f, .02f, .03f}, 3);
        b.dye = {1, 1, 1};
        if (b.mid()) {
            // Spreader braces.
            b.beam(M::Steel, {x * .95f, H * .45f, zf * .55f + .03f}, {x * .95f, H * .45f, zb * .55f - .03f}, .003f, .012f, 4, {1, 0, 0});
            if (b.fine()) for (float z : {zf * .55f + .03f, zb * .55f - .03f}) b.stud(M::Steel, {x * .95f + sx * .004f, H * .45f, z}, {sx, 0, 0}, .006f, 4);
        }
    }
    if (b.mid()) for (float t : {.25f, .6f}) b.beam(M::Aluminum, {-W * .5f, H * t, mixf(zb, -.04f, t)}, {W * .5f, H * t, mixf(zb, -.04f, t)}, .01f, .01f, 5, {0, 0, 1});
    // Treads with ribs.
    for (int i = 0; i < steps; ++i) {
        const float t = (i + 1.f) / (steps + 1.f), y = .04f + (H - .08f) * t, z = mixf(zf, .06f, t);
        const float hw = W * .5f * (1.f - .1f * t) - .012f;
        b.box(M::Aluminum, {0, y, z - .02f}, {hw, .012f, .055f}, 6);
        if (b.fine()) for (int k = 0; k < 5; ++k) b.box(M::Aluminum, {0, y + .013f, z - .065f + k * .022f}, {hw - .01f, .0015f, .003f}, 7);
    }
    // Moulded top cap with tool tray.
    b.dye = {1.2f, .5f, .15f};
    b.box(M::Plastic, {0, H - .02f, .0f}, {W * .5f * .9f + .02f, .025f, .12f}, 8);
    if (b.fine()) {
        b.dye = kBlack;
        b.box(M::Plastic, {0, H + .0055f, .03f}, {W * .3f, .001f, .05f}, 9);
        for (float x : {-W * .32f, W * .32f}) b.cyl(M::Plastic, {x, H - .02f, .07f}, {x, H + .006f, .07f}, .012f, .012f, 8, 9);
    }
    b.dye = {1, 1, 1};
    b.socket("climb", {0, .3f, zf + .1f}, {0, 0, 1});
    b.socket("top", {0, H, 0}, {0, 1, 0});
}

// ---------------------------------------------------------------- containers
void wheelieBin(Builder& b) {
    const float H = b.v(.95f, .04f), W = b.v(.58f, .05f), D = .72f, wr = .1f;
    const Vec3 green{.2f, .42f, .25f};
    b.dye = green;
    frustum(b, M::Plastic, {0, .06f, .02f}, H - .1f, {W * .43f, D * .4f}, {W * .5f, D * .5f}, 1, true, b.detail == 2);
    if (b.mid()) {
        // Rim lip, front ribs, foot ledge, rear handle bar.
        b.box(M::Plastic, {0, H - .05f, .02f}, {W * .5f + .012f, .02f, D * .5f + .012f}, 2);
        b.box(M::Plastic, {0, .03f, D * .4f - .02f}, {W * .3f, .03f, .04f}, 3);
        for (int k = 0; k < (b.fine() ? 4 : 2); ++k) {
            const float t = (k + .5f) / (b.fine() ? 4.f : 2.f), x = -W * .35f + W * .7f * t;
            b.beam(M::Plastic, {x * .86f, .12f, D * .4f + .015f}, {x, H - .12f, D * .5f + .015f}, .012f, .008f, 4, {1, 0, 0});
        }
        b.box(M::Plastic, {0, H - .12f, -D * .5f + .0f}, {W * .3f, .07f, .03f}, 5);
        b.dye = kBlack;
        b.cyl(M::Plastic, {-W * .3f, H - .06f, -D * .5f - .05f}, {W * .3f, H - .06f, -D * .5f - .05f}, .016f, .016f, b.rs(2), 6);
        for (float s : {-1.f, 1.f}) b.beam(M::Plastic, {s * W * .28f, H - .1f, -D * .5f + .02f}, {s * W * .28f, H - .06f, -D * .5f - .05f}, .015f, .015f, 6);
        b.dye = green;
    }
    // Axle and wheels at the back.
    b.dye = {1, 1, 1};
    b.cyl(M::Steel, {-W * .5f - .04f, wr, -D * .4f + .02f}, {W * .5f + .04f, wr, -D * .4f + .02f}, .012f, .012f, 8, 7);
    for (float s : {-1.f, 1.f}) {
        b.dye = kBlack;
        b.cyl(M::Rubber, {s * (W * .5f + .005f), wr, -D * .4f + .02f}, {s * (W * .5f + .055f), wr, -D * .4f + .02f}, wr, wr, b.detail == 2 ? 8 : 16, 8);
        if (b.mid()) {
            b.dye = kGraphite;
            b.cyl(M::Plastic, {s * (W * .5f + .05f), wr, -D * .4f + .02f}, {s * (W * .5f + .058f), wr, -D * .4f + .02f}, wr * .6f, wr * .55f, b.rs(2), 9);
            if (b.fine()) for (int k = 0; k < 5; ++k) {
                const float a = kTwoPi * k / 5.f;
                b.stud(M::Plastic, {s * (W * .5f + .058f), wr + wr * .4f * dm::sin(a), -D * .4f + .02f + wr * .4f * dm::cos(a)}, {s, 0, 0}, .008f, 9);
            }
        }
    }
    if (b.fine()) {
        // House number decal.
        b.dye = kWhite;
        b.box(M::Plastic, {0, H * .6f, D * .5f - .02f}, {.05f, .06f, .0008f}, 10);
        b.dye = kBlack;
        b.box(M::Plastic, {0, H * .6f, D * .5f - .019f}, {.008f, .04f, .0008f}, 11);
    }
    b.dye = green;
    b.part("lid", PropJoint::Hinge, {0, H - .02f, -D * .5f - .01f}, {-1, 0, 0}, 0.f, 2.6f);
    b.box(M::Plastic, {0, H, .03f}, {W * .5f + .02f, .015f, D * .5f + .03f}, 12);
    if (b.mid()) {
        b.box(M::Plastic, {0, H - .03f, D * .5f + .055f}, {W * .4f, .03f, .012f}, 13);
        b.box(M::Plastic, {0, H + .018f, .03f}, {W * .4f, .004f, D * .38f}, 14);
        for (float s : {-1.f, 1.f}) b.cyl(M::Plastic, {s * W * .3f - .04f, H - .02f, -D * .5f - .01f}, {s * W * .3f + .04f, H - .02f, -D * .5f - .01f}, .014f, .014f, 8, 15);
    }
    b.collider({0, H, .03f}, {W * .5f + .02f, .02f, D * .5f + .03f});
    b.dye = {1, 1, 1};
    b.socket("interaction", {0, H - .05f, D * .5f + .2f});
    b.socket("handle", {0, H - .06f, -D * .5f - .05f}, {0, 0, -1});
    b.socket("contents", {0, H * .5f, 0}, {0, 1, 0});
}

void oilDrum(Builder& b) {
    const float H = b.v(.88f, .03f), R = b.v(.29f, .03f);
    const Vec3 paint{.45f + .6f * b.hashUnit(1), .5f, .9f - .5f * b.hashUnit(1)};
    b.dye = paint;
    Builder::LatheOpts caps; caps.capStart = caps.capEnd = true;
    std::vector<Vec2> path{{R - .01f, 0}, {R, .01f}, {R, .02f}};
    if (b.mid()) {
        for (float y : {H / 3.f, 2.f * H / 3.f}) {
            path.push_back({R, y - .02f}); path.push_back({R + .012f, y - .008f});
            path.push_back({R + .012f, y + .008f}); path.push_back({R, y + .02f});
        }
        if (b.fine()) for (float y : {H * .18f, H * .5f, H * .82f}) {
            path.push_back({R, y - .006f}); path.push_back({R + .003f, y}); path.push_back({R, y + .006f});
        }
        std::sort(path.begin() + 3, path.end(), [](Vec2 a, Vec2 c) { return a.y < c.y; });
    }
    path.push_back({R, H - .02f}); path.push_back({R, H - .01f}); path.push_back({R - .01f, H});
    path.push_back({R - .018f, H}); path.push_back({R - .018f, H - .012f}); path.push_back({0, H - .012f});
    b.lathe(M::Steel, at({}), path, b.fine() ? b.rs() * 2 : b.rs(), 1, caps);
    if (b.mid()) {
        // Bungs and a hazard label.
        b.dye = {1, 1, 1};
        for (float x : {-R * .6f, R * .6f}) {
            b.cyl(M::Steel, {x, H - .012f, 0}, {x, H - .002f, 0}, x < 0 ? .03f : .02f, x < 0 ? .028f : .018f, b.rs(2), 2);
            if (b.fine()) b.box(M::Steel, {x, H, 0}, {x < 0 ? .02f : .012f, .003f, .004f}, 3);
        }
    }
    if (b.fine()) {
        b.dye = {1.2f, .55f, .12f};
        b.obox(M::Plastic, Frame{{0, H * .62f, R + .0008f}, {.7071f, .7071f, 0}, {-.7071f, .7071f, 0}, {0, 0, 1}}, {.06f, .06f, .0008f}, 4);
        b.dye = kWhite;
        b.box(M::Plastic, {0, H * .42f, R + .0008f}, {.1f, .04f, .0008f}, 5);
    }
    b.dye = {1, 1, 1};
    b.cylindrical = true;
    b.socket("top", {0, H, 0}, {0, 1, 0});
    b.socket("bung", {-R * .6f, H, 0}, {0, 1, 0});
}

void jerrycan(Builder& b) {
    const float H = b.v(.47f, .03f), L = .345f, T = .165f;
    const Vec3 paint = b.hashUnit(1) < .5f ? Vec3{.55f, .62f, .4f} : Vec3{1.05f, .25f, .2f};
    b.dye = paint;
    b.box(M::Steel, {0, H * .5f - .01f, 0}, {T * .5f, H * .5f - .01f, L * .5f}, 1);
    if (b.mid()) {
        // X embossing and perimeter beads on both faces, weld seam.
        for (float s : {-1.f, 1.f}) {
            const float x = s * (T * .5f + .003f);
            b.beam(M::Steel, {x, .07f, -L * .5f + .05f}, {x, H - .1f, L * .5f - .05f}, .003f, .012f, 2, {1, 0, 0});
            b.beam(M::Steel, {x, .07f, L * .5f - .05f}, {x, H - .1f, -L * .5f + .05f}, .003f, .012f, 2, {1, 0, 0});
            if (b.fine()) {
                b.box(M::Steel, {x, .05f, 0}, {.003f, .006f, L * .5f - .03f}, 3);
                b.box(M::Steel, {x, H - .08f, 0}, {.003f, .006f, L * .5f - .03f}, 3);
            }
        }
        b.box(M::Steel, {0, H * .5f - .01f, 0}, {.004f, H * .5f - .01f, L * .5f + .003f}, 4);
    }
    // Three handles across the top and the spout with a cam-lever cap.
    for (int k = -1; k <= 1; ++k) {
        const float z = k * .06f - .03f;
        b.cyl(M::Steel, {-T * .25f, H + .02f, z}, {T * .25f, H + .02f, z}, .009f, .009f, b.rs(3), 5);
        for (float s : {-1.f, 1.f}) b.box(M::Steel, {s * T * .25f, H, z}, {.006f, .02f, .006f}, 5);
    }
    b.cyl(M::Steel, {0, H - .03f, L * .5f - .06f}, {0, H + .02f, L * .5f - .02f}, .022f, .02f, b.rs(2), 6);
    if (b.mid()) {
        b.dye = {1, 1, 1};
        b.cyl(M::Steel, {0, H + .02f, L * .5f - .02f}, {0, H + .035f, L * .5f - .008f}, .025f, .024f, b.rs(2), 7);
        if (b.fine()) {
            b.beam(M::Steel, {0, H + .035f, L * .5f - .008f}, {0, H + .01f, L * .5f - .1f}, .006f, .004f, 8, {1, 0, 0});
            b.cyl(M::Steel, {-.02f, H + .012f, L * .5f - .1f}, {.02f, H + .012f, L * .5f - .1f}, .004f, .004f, 6, 8);
        }
    }
    b.dye = {1, 1, 1};
    b.socket("grip", {0, H + .02f, -.03f}, {0, 1, 0});
    b.socket("spout", {0, H + .035f, L * .5f - .008f}, {0, 1, 1});
}

void cardboardBox(Builder& b) {
    const float W = b.v(.5f, .1f), D = b.v(.38f, .1f), H = b.v(.36f, .1f), t = .004f;
    // Open box: bottom and four walls.
    b.box(M::Cardboard, {0, t * .5f, 0}, {W * .5f, t * .5f, D * .5f}, 1);
    for (float s : {-1.f, 1.f}) {
        b.box(M::Cardboard, {0, H * .5f, s * (D * .5f - t * .5f)}, {W * .5f, H * .5f, t * .5f}, 2);
        b.box(M::Cardboard, {s * (W * .5f - t * .5f), H * .5f, 0}, {t * .5f, H * .5f, D * .5f - t}, 3);
    }
    // Flaps hinged at the top edges, folded outwards.
    if (b.mid()) for (float s : {-1.f, 1.f}) {
        const float a1 = .5f + .25f * (1.f + b.jit(10 + (s > 0), 1)), a2 = 1.2f + .2f * (1.f + b.jit(12 + (s > 0), 1));
        const float fl = D * .5f;
        b.obox(M::Cardboard, rotX({0, H + fl * .5f * dm::cos(a1), s * (D * .5f + fl * .5f * dm::sin(a1))}, s * a1), {W * .5f - .003f, fl * .5f, t * .5f}, 4);
        const float fs = D * .5f;
        b.obox(M::Cardboard, rotZ({s * (W * .5f + fs * .5f * dm::sin(a2)), H + fs * .5f * dm::cos(a2), 0}, -s * a2), {t * .5f, fs * .5f, D * .5f - .006f}, 5);
    }
    if (b.fine()) {
        // Packing paper, tape over the side seams, a shipping label with a bar code, handle slots.
        b.dye = {1.3f, 1.28f, 1.25f};
        Builder::LatheOpts p; p.capStart = true; p.wobble = .25f; p.folds = .12f;
        b.lathe(M::Cloth, at({0, H - .06f, 0}), {{std::min(W, D) * .45f, 0}, {std::min(W, D) * .35f, .05f}, {0, .07f}}, b.rs(), 6, p);
        b.dye = {1.05f, .85f, .55f};
        for (float s : {-1.f, 1.f}) b.box(M::Plastic, {0, H - .03f, s * (D * .5f + .0005f)}, {.025f, .03f, .0005f}, 7);
        b.dye = kWhite;
        b.box(M::Plastic, {W * .15f, H * .45f, D * .5f + .0006f}, {.07f, .045f, .0006f}, 8);
        b.dye = kBlack;
        b.bevel = 0;
        for (int k = 0; k < 12; ++k) b.box(M::Plastic, {W * .15f - .05f + k * .009f, H * .43f, D * .5f + .0013f}, {.0015f + .001f * (k % 3 == 0), .018f, .0003f}, 9);
        b.bevel = 1;
        b.dye = {.25f, .2f, .16f};
        for (float s : {-1.f, 1.f}) b.box(M::Cardboard, {s * (W * .5f + .0005f), H * .75f, 0}, {.0006f, .015f, .05f}, 10);
        b.dye = {.9f, .25f, .2f};
        b.box(M::Plastic, {-W * .25f, H * .6f, D * .5f + .0006f}, {.05f, .03f, .0006f}, 11);
    }
    b.dye = {1, 1, 1};
    b.socket("contents", {0, H * .5f, 0}, {0, 1, 0});
    b.socket("grip", {W * .5f, H * .75f, 0}, {1, 0, 0});
}

void toolbox(Builder& b) {
    const float W = b.v(.5f, .08f), D = b.v(.22f, .08f), Hb = b.v(.17f, .08f);
    const Vec3 red{1.1f, .22f, .18f};
    b.dye = red;
    b.box(M::Steel, {0, Hb * .5f, 0}, {W * .5f, Hb * .5f, D * .5f}, 1);
    if (b.mid()) {
        b.box(M::Steel, {0, Hb - .006f, 0}, {W * .5f + .004f, .006f, D * .5f + .004f}, 2); // rolled rim
        b.dye = kBlack;
        for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f}) b.box(M::Rubber, {sx * (W * .5f - .03f), .003f, sz * (D * .5f - .03f)}, {.02f, .003f, .02f}, 3);
        b.dye = {1, 1, 1};
        for (float s : {-1.f, 1.f}) {
            // Spring latches.
            b.box(M::Steel, {s * W * .32f, Hb - .015f, D * .5f + .006f}, {.025f, .025f, .004f}, 4);
            if (b.fine()) {
                b.box(M::Steel, {s * W * .32f, Hb + .012f, D * .5f + .01f}, {.018f, .015f, .003f}, 5);
                b.torus(M::Steel, rotX({s * W * .32f, Hb - .045f, D * .5f + .012f}, kPi * .5f), .008f, .0025f, 8, 4, 5);
            }
        }
    }
    b.dye = red;
    b.part("lid", PropJoint::Hinge, {0, Hb, -D * .5f}, {-1, 0, 0}, 0.f, 1.9f);
    frustum(b, M::Steel, {0, Hb, 0}, .05f, {W * .5f + .004f, D * .5f + .004f}, {W * .5f - .02f, D * .5f - .03f}, 6);
    if (b.mid()) {
        b.box(M::Steel, {0, Hb + .052f, 0}, {W * .4f, .003f, D * .2f}, 7);
        b.dye = kBlack;
        b.cyl(M::Plastic, {-W * .22f, Hb + .085f, 0}, {W * .22f, Hb + .085f, 0}, .012f, .012f, b.rs(2), 8);
        for (float s : {-1.f, 1.f}) b.beam(M::Steel, {s * W * .22f, Hb + .05f, 0}, {s * W * .22f, Hb + .085f, 0}, .008f, .006f, 9);
        if (b.fine()) {
            b.dye = {1, 1, 1};
            for (float s : {-1.f, 1.f}) b.cyl(M::Steel, {s * W * .3f - .04f, Hb, -D * .5f - .004f}, {s * W * .3f + .04f, Hb, -D * .5f - .004f}, .005f, .005f, 6, 10);
            b.dye = kWhite;
            b.box(M::Plastic, {0, Hb + .025f, D * .5f - .01f}, {.05f, .01f, .0006f}, 11);
        }
    }
    b.collider({0, Hb + .03f, 0}, {W * .5f, .03f, D * .5f});
    b.dye = {1, 1, 1};
    b.socket("grip", {0, Hb + .09f, 0}, {0, 1, 0});
    b.socket("contents", {0, Hb * .5f, 0}, {0, 1, 0});
}

// ---------------------------------------------------------------- lighting
/// Bulb: glowing Lamp core (emissive when lit).
void bulb(Builder& b, Vec3 c, float r, Vec3 dir = {0, -1, 0}) {
    std::vector<Vec2> path;
    const int rows = b.fine() ? 6 : 3;
    for (int i = 0; i <= rows; ++i) {
        const float a = kPi * i / rows;
        path.push_back({r * dm::sin(a), -r * 1.25f * dm::cos(a)});
    }
    b.lathe(M::Lamp, along(c, dir * -1.f), path, b.rs(2), 0);
}

void deskLamp(Builder& b) {
    const float L1 = b.v(.4f, .08f), L2 = b.v(.38f, .08f), Rb = .1f;
    const Vec3 paint = b.hashUnit(1) < .5f ? kBlack : Vec3{.3f, .55f, .9f};
    b.dye = paint;
    Builder::LatheOpts caps; caps.capStart = caps.capEnd = true;
    b.lathe(M::Steel, at({}), {{Rb, 0}, {Rb, .02f}, {Rb * .9f, .035f}, {.03f, .045f}}, b.rs(), 1, caps);
    // Two arms with springs, angled up then forward-down.
    const Vec3 j0{0, .06f, -.03f};
    const Vec3 j1 = j0 + fuhgl::math::normalize(Vec3{0, 1, .35f}) * L1;
    const Vec3 j2 = j1 + fuhgl::math::normalize(Vec3{0, -.15f, 1}) * L2;
    b.cyl(M::Steel, {-.025f, j0.y, j0.z}, {.025f, j0.y, j0.z}, .02f, .02f, b.rs(2), 2);
    b.beam(M::Steel, {0, .035f, j0.z}, j0, .015f, .015f, 2);
    for (float s : {-1.f, 1.f}) {
        b.dye = {1, 1, 1};
        b.cyl(M::Aluminum, j0 + Vec3{s * .012f, 0, 0}, j1 + Vec3{s * .012f, 0, 0}, .007f, .007f, b.rs(3), 3);
        b.cyl(M::Aluminum, j1 + Vec3{s * .012f, 0, 0}, j2 + Vec3{s * .012f, 0, 0}, .007f, .007f, b.rs(3), 3);
    }
    if (b.fine()) {
        // Tension springs beside the arms.
        for (int arm = 0; arm < 2; ++arm) {
            const Vec3 a = arm ? j1 : j0, c = arm ? j2 : j1;
            const Vec3 d = fuhgl::math::normalize(c - a), side{1, 0, 0}, up = fuhgl::math::cross(d, side);
            std::vector<Vec3> helix;
            const Vec3 o = a + side * .028f + up * .01f + d * .06f;
            for (int i = 0; i <= 60; ++i) {
                const float t = i / 60.f, an = kTwoPi * 14.f * t;
                helix.push_back(o + d * (.12f * t) + (side * dm::cos(an) + up * dm::sin(an)) * .006f);
            }
            b.tube(M::Steel, helix, {.0012f}, 4, 4, false);
            b.cyl(M::Steel, o, o - d * .05f, .001f, .001f, 4, 4);
            b.cyl(M::Steel, o + d * .12f, o + d * .2f, .001f, .001f, 4, 4);
        }
    }
    b.dye = paint;
    for (const Vec3& j : {j1, j2}) b.cyl(M::Steel, j - Vec3{.022f, 0, 0}, j + Vec3{.022f, 0, 0}, .011f, .011f, b.rs(3), 5);
    if (b.mid()) b.cyl(M::Plastic, j1 + Vec3{.022f, 0, 0}, j1 + Vec3{.035f, 0, 0}, .016f, .016f, b.rs(3), 6);
    // Conical shade pointing down and forward, with a bulb inside.
    const Vec3 sd = fuhgl::math::normalize(Vec3{0, -1, .45f});
    const Frame sf = along(j2 + Vec3{0, -.015f, .02f}, sd * -1.f);
    Builder::LatheOpts o;
    b.lathe(M::Steel, sf, b.mid() ? std::vector<Vec2>{{.085f, -.14f}, {.08f, -.12f}, {.04f, -.03f}, {.025f, 0}, {.02f, .02f}, {0, .025f}}
                                  : std::vector<Vec2>{{.085f, -.14f}, {.025f, 0}, {0, .02f}}, b.rs(), 7, o);
    b.dye = kWhite;
    b.lathe(M::Steel, sf, {{.022f, -.01f}, {.038f, -.035f}, {.077f, -.12f}, {.081f, -.138f}}, b.rs(), 8, o);
    b.dye = {1, 1, 1};
    const Vec3 bc = sf.point({0, -.06f, 0});
    bulb(b, bc, .025f, sd);
    if (b.mid()) {
        b.dye = kBlack;
        b.box(M::Plastic, {.0f, .02f, .07f}, {.012f, .006f, .012f}, 9); // switch
        if (b.fine()) {
            std::vector<Vec3> cable;
            for (int i = 0; i <= 8; ++i) {
                const float t = i / 8.f;
                cable.push_back({.05f * dm::sin(t * 2.f), .004f + .01f * (1.f - t), -Rb * .8f - .35f * t});
            }
            b.tube(M::Rubber, cable, {.004f}, 5, 10);
        }
    }
    b.dye = {1, 1, 1};
    electricLight(b, bc + sd * .04f, .8f, 3.5f);
    b.socket("light", bc, sd);
    b.socket("grip", j2 + Vec3{0, .02f, -.02f}, {0, 1, 0});
}

void floorLamp(Builder& b) {
    const float H = b.v(1.9f, .06f), reach = b.v(1.1f, .1f);
    // Marble block base, arched steel tube, dome shade.
    b.box(M::Marble, {0, .1f, 0}, {.17f, .1f, .12f}, 1);
    if (b.mid()) {
        b.dye = kBlack;
        b.box(M::Rubber, {0, .003f, 0}, {.15f, .003f, .1f}, 2);
        b.dye = {1, 1, 1};
        b.cyl(M::Steel, {0, .2f, 0}, {0, .23f, 0}, .03f, .025f, b.rs(2), 3);
    }
    std::vector<Vec3> arc;
    const int n = b.fine() ? 28 : b.mid() ? 12 : 5;
    for (int i = 0; i <= n; ++i) {
        const float t = static_cast<float>(i) / n, a = kPi * .5f * t * 1.15f;
        arc.push_back({0, .22f + (H - .22f) * dm::sin(std::min(a, kPi * .5f)) - (a > kPi * .5f ? (a - kPi * .5f) * .4f : 0.f), reach * (1.f - dm::cos(a))});
    }
    b.tube(M::Steel, arc, {.014f, .011f}, b.rs(3), 4);
    const Vec3 end = arc.back();
    Builder::LatheOpts o;
    const Vec3 sc = end + Vec3{0, -.06f, .02f};
    b.dye = {1, 1, 1};
    b.lathe(M::Aluminum, at(sc), b.mid() ? std::vector<Vec2>{{.2f, -.2f}, {.195f, -.17f}, {.16f, -.08f}, {.09f, -.01f}, {.03f, .03f}, {0, .035f}}
                                         : std::vector<Vec2>{{.2f, -.2f}, {.09f, -.01f}, {0, .035f}}, b.rs() * (b.fine() ? 2 : 1), 5, o);
    b.dye = kWhite;
    b.lathe(M::Aluminum, at(sc), {{.025f, .02f}, {.085f, -.02f}, {.155f, -.09f}, {.19f, -.19f}}, b.rs(), 6, o);
    b.dye = {1, 1, 1};
    if (b.mid()) b.cyl(M::Steel, sc + Vec3{0, .03f, 0}, end, .01f, .012f, 8, 7);
    bulb(b, sc + Vec3{0, -.07f, 0}, .035f);
    if (b.fine()) {
        b.dye = kBlack;
        std::vector<Vec3> cable{{0, .21f, -.12f}, {0, .05f, -.2f}, {0, .006f, -.35f}, {.05f, .006f, -.6f}};
        b.tube(M::Rubber, cable, {.004f}, 5, 8);
        b.box(M::Plastic, {.05f, .012f, -.62f}, {.03f, .012f, .045f}, 9); // foot switch
    }
    b.dye = {1, 1, 1};
    electricLight(b, sc + Vec3{0, -.15f, 0}, 1.4f, 6.f);
    b.socket("light", sc + Vec3{0, -.1f, 0}, {0, -1, 0});
    b.socket("grip", {0, .2f, 0}, {0, 1, 0});
}

void pendantLamp(Builder& b) {
    const float Rg = b.v(.13f, .1f), Hc = b.v(1.f, .1f);
    // Glass globe (open at the top) around an Edison-style bulb.
    const float yc = Rg;
    std::vector<Vec2> globe;
    const int rows = b.fine() ? 10 : b.mid() ? 6 : 4;
    for (int i = 0; i <= rows; ++i) {
        const float a = kPi * .85f * i / rows;
        globe.push_back({Rg * dm::sin(a), yc - Rg * dm::cos(a)});
    }
    Builder::LatheOpts o;
    b.lathe(M::Glass, at({}), globe, b.rs(), 1, o);
    const float ytop = yc - Rg * dm::cos(kPi * .85f);
    b.dye = {.9f, .8f, .55f};
    b.cyl(M::Bronze, {0, ytop - .01f, 0}, {0, ytop + .05f, 0}, Rg * dm::sin(kPi * .85f) + .006f, .022f, b.rs(), 2);
    b.cyl(M::Bronze, {0, ytop + .05f, 0}, {0, ytop + .09f, 0}, .02f, .018f, b.rs(2), 3);
    if (b.fine()) b.torus(M::Bronze, at({0, ytop + .07f, 0}), .021f, .003f, b.rs(), 4, 3);
    b.dye = {1, 1, 1};
    bulb(b, {0, yc, 0}, Rg * .35f, {0, 1, 0});
    if (b.fine()) {
        // Visible spiral filament.
        std::vector<Vec3> fil;
        for (int i = 0; i <= 30; ++i) {
            const float t = i / 30.f, a = kTwoPi * 3.f * t;
            fil.push_back({Rg * .12f * dm::cos(a), yc - Rg * .15f + Rg * .3f * t, Rg * .12f * dm::sin(a)});
        }
        b.tube(M::Lamp, fil, {.0015f}, 4, 4);
    }
    // Cable and ceiling canopy.
    b.dye = kBlack;
    b.cyl(M::Rubber, {0, ytop + .09f, 0}, {0, Hc - .04f, 0}, .003f, .003f, b.mid() ? 6 : 4, 5);
    b.dye = {.9f, .8f, .55f};
    b.lathe(M::Bronze, at({0, Hc - .04f, 0}), {{.01f, 0}, {.05f, .005f}, {.06f, .03f}, {.06f, .04f}, {0, .04f}}, b.rs(), 6);
    b.dye = {1, 1, 1};
    electricLight(b, {0, yc, 0}, 1.f, 5.f);
    b.cylindrical = true;
    b.socket("hang", {0, Hc, 0}, {0, 1, 0});
    b.socket("light", {0, yc, 0}, {0, -1, 0});
}

void wallSconce(Builder& b) {
    const float reach = b.v(.16f, .1f), Hp = .16f;
    const Vec3 brass{.9f, .8f, .55f};
    b.dye = brass;
    // Round back plate (wall plane z = 0, bottom at y = 0), arm, cup, glass cylinder.
    b.cyl(M::Bronze, {0, Hp * .5f, 0}, {0, Hp * .5f, .015f}, Hp * .5f, Hp * .48f, b.rs(), 1);
    if (b.fine()) for (float y : {Hp * .15f, Hp * .85f}) b.stud(M::Bronze, {0, y, .015f}, {0, 0, 1}, .006f, 1);
    std::vector<Vec3> arm;
    const int n = b.fine() ? 10 : 3;
    for (int i = 0; i <= n; ++i) {
        const float t = static_cast<float>(i) / n;
        arm.push_back({0, Hp * .5f + .06f * dm::sin(kPi * t * .9f), .015f + reach * t});
    }
    b.tube(M::Bronze, arm, {.009f, .007f}, b.rs(3), 2);
    const Vec3 c = arm.back() + Vec3{0, .005f, 0};
    b.lathe(M::Bronze, at(c), {{0, -.01f}, {.025f, -.008f}, {.04f, .02f}, {.042f, .03f}, {.035f, .03f}}, b.rs(), 3);
    b.dye = {1, 1, 1};
    b.lathe(M::Glass, at(c + Vec3{0, .02f, 0}), {{.05f, 0}, {.052f, .02f}, {.052f, .18f}, {.05f, .2f}}, b.rs(), 4);
    bulb(b, c + Vec3{0, .08f, 0}, .022f, {0, 1, 0});
    electricLight(b, c + Vec3{0, .1f, 0}, .7f, 4.f);
    b.socket("mount", {0, Hp * .5f, 0}, {0, 0, -1});
    b.socket("light", c + Vec3{0, .1f, 0}, {0, 1, 0});
}

void workLight(Builder& b) {
    const float H = b.v(1.5f, .08f), R = b.v(.4f, .06f);
    const Vec3 yellow{1.25f, 1.02f, .2f};
    const float hub = .55f;
    // Tripod with braces, telescoping pole and a clamp knob.
    b.dye = yellow;
    for (int k = 0; k < 3; ++k) {
        const float a = kTwoPi * k / 3.f + kPi * .5f;
        const Vec3 d{dm::cos(a), 0, dm::sin(a)};
        b.cyl(M::Steel, {0, hub, 0}, d * R + Vec3{0, .03f, 0}, .012f, .012f, b.rs(3), 1);
        b.dye = kBlack;
        b.box(M::Rubber, d * R + Vec3{0, .015f, 0}, {.02f, .015f, .02f}, 2);
        b.dye = yellow;
        if (b.mid()) b.cyl(M::Steel, {0, hub - .2f, 0}, d * (R * .45f) + Vec3{0, hub * .5f, 0}, .006f, .006f, 6, 3);
    }
    b.cyl(M::Steel, {0, hub - .22f, 0}, {0, hub + .4f, 0}, .018f, .018f, b.rs(2), 4);
    b.dye = {1, 1, 1};
    b.cyl(M::Steel, {0, hub + .4f, 0}, {0, H - .05f, 0}, .013f, .013f, b.rs(2), 5);
    b.dye = kBlack;
    b.cyl(M::Plastic, {0, hub + .38f, 0}, {0, hub + .44f, 0}, .025f, .025f, b.rs(2), 6);
    if (b.mid()) b.cyl(M::Plastic, {.025f, hub + .41f, 0}, {.06f, hub + .41f, 0}, .006f, .015f, 8, 6);
    // T-bar with two LED flood heads.
    b.dye = yellow;
    b.cyl(M::Steel, {-.3f, H - .05f, 0}, {.3f, H - .05f, 0}, .012f, .012f, b.rs(3), 7);
    for (float s : {-1.f, 1.f}) {
        const Vec3 c{s * .17f, H, .02f};
        const Frame f = rotX(c, -.25f);
        b.dye = yellow;
        b.obox(M::Aluminum, f, {.12f, .1f, .03f}, 8);
        b.dye = kBlack;
        if (b.mid()) b.obox(M::Plastic, Frame{f.point({0, 0, .03f}), f.x, f.y, f.z}, {.115f, .095f, .004f}, 9);
        if (b.fine()) {
            for (int k = 0; k < 7; ++k)
                b.obox(M::Aluminum, Frame{f.point({-.1f + k * .033f, 0, -.04f}), f.x, f.y, f.z}, {.003f, .09f, .012f}, 10);
            std::vector<Vec3> handle;
            for (int i = 0; i <= 8; ++i) {
                const float a = kPi * i / 8.f;
                handle.push_back(f.point({.09f * dm::cos(a), .1f + .04f * dm::sin(a), 0}));
            }
            b.tube(M::Plastic, handle, {.008f}, 5, 11);
            b.cyl(M::Plastic, f.point({s * .13f, 0, 0}), f.point({s * .15f, 0, 0}), .02f, .02f, 8, 12);
        }
        b.dye = {1, 1, 1};
        b.obox(M::Lamp, Frame{f.point({0, 0, .035f}), f.x, f.y, f.z}, {.1f, .08f, .002f}, 13);
        electricLight(b, f.point({0, 0, .2f}), 1.8f, 9.f);
    }
    if (b.fine()) {
        b.dye = kBlack;
        std::vector<Vec3> cable{{0, H - .1f, -.02f}, {0, hub, -.03f}, {0, .2f, -.15f}, {0, .006f, -.5f}};
        b.tube(M::Rubber, cable, {.005f}, 5, 14);
    }
    b.dye = {1, 1, 1};
    b.socket("light", {0, H, .2f}, {0, 0, 1});
    b.socket("grip", {0, hub + .41f, 0}, {0, 1, 0});
}

// ---------------------------------------------------------------- PA-2d additions
void filingCabinet(Builder& b) {
    const float W = b.v(.47f, .05f), D = b.v(.62f, .05f), H = b.v(1.32f, .06f), t = .008f;
    const Vec3 paint = b.hashUnit(1) < .5f ? kGraphite : Vec3{1.05f, 1.06f, 1.02f};
    const int n = 4;
    const float y0 = .05f, dh = (H - y0 - t) / n;
    // Steel carcass, open at the front, on a recessed plinth.
    b.dye = paint;
    for (float sx : {-1.f, 1.f}) b.box(M::Steel, {sx * (W * .5f - t * .5f), H * .5f, 0}, {t * .5f, H * .5f, D * .5f}, 1);
    b.box(M::Steel, {0, H - t * .5f, 0}, {W * .5f, t * .5f, D * .5f}, 1);
    b.box(M::Steel, {0, H * .5f, -D * .5f + t * .5f}, {W * .5f - t, H * .5f, t * .5f}, 1);
    b.box(M::Steel, {0, y0 * .5f, -.01f}, {W * .5f - t, y0 * .5f, D * .5f - .02f}, 2);
    auto front = [&](float yc, float z, unsigned salt) {
        b.dye = paint;
        b.box(M::Steel, {0, yc, z}, {W * .5f - t - .002f, dh * .5f - .004f, .01f}, salt);
        b.dye = {1, 1, 1};
        if (b.mid()) b.box(M::Aluminum, {0, yc + dh * .22f, z + .02f}, {.07f, .008f, .01f}, salt + 1);
        if (b.fine()) {
            // Recessed grip, label holder with a paper card, lock on the top drawer.
            b.dye = kBlack;
            b.box(M::Plastic, {0, yc + dh * .22f - .012f, z + .011f}, {.065f, .004f, .002f}, salt + 2);
            b.dye = {1, 1, 1};
            b.box(M::Aluminum, {0, yc + dh * .05f, z + .012f}, {.045f, .018f, .002f}, salt + 3);
            b.box(M::Cardboard, {0, yc + dh * .05f, z + .0135f}, {.04f, .014f, .0006f}, salt + 4);
        }
    };
    // Lower drawers are fixed fronts; the top drawer slides out along +z.
    for (int i = 0; i < n - 1; ++i) front(y0 + dh * (i + .5f), D * .5f - .01f, 10 + static_cast<unsigned>(i) * 8u);
    if (b.fine()) {
        b.dye = kBlack;
        b.cyl(M::Plastic, {W * .3f, H - .04f, D * .5f}, {W * .3f, H - .04f, D * .5f + .012f}, .012f, .012f, 10, 5);
        b.dye = {1, 1, 1};
    }
    b.socket("top", {0, H, 0}, {0, 1, 0});
    const float yc = y0 + dh * (n - .5f);
    b.part("drawer", PropJoint::Slide, {0, yc, D * .5f}, {0, 0, 1}, 0, D * .75f);
    front(yc, D * .5f - .01f, 60);
    b.dye = paint;
    const float dw = W * .5f - t - .01f, dd = D - .06f, dz = D * .5f - .02f - dd * .5f, dy = dh * .5f - .03f;
    for (float sx : {-1.f, 1.f}) b.box(M::Steel, {sx * (dw - .003f), yc - .01f, dz}, {.003f, dy, dd * .5f}, 70);
    b.box(M::Steel, {0, yc - .01f - dy + .003f, dz}, {dw, .003f, dd * .5f}, 70);
    b.box(M::Steel, {0, yc - .01f, dz - dd * .5f + .003f}, {dw - .006f, dy, .003f}, 70);
    b.dye = {1, 1, 1};
    if (b.fine()) for (int k = 0; k < 6; ++k) {
        // Hanging folders.
        b.dye = k % 2 ? Vec3{.7f, .85f, .7f} : Vec3{1.f, 1.f, .9f};
        b.box(M::Cardboard, {0, yc - .03f, dz - dd * .4f + k * dd * .14f}, {dw - .02f, dy * .8f, .003f}, 71 + static_cast<unsigned>(k));
    }
    b.dye = {1, 1, 1};
    b.socket("handle", {0, yc + dh * .22f, D * .5f + .03f}, {0, 0, 1});
}

void fireExtinguisher(Builder& b) {
    const float R = b.v(.08f, .08f), H = b.v(.5f, .06f);
    const Vec3 red{1.15f, .14f, .1f};
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    b.dye = red;
    b.lathe(M::Steel, at({}), b.mid() ? std::vector<Vec2>{{R * .9f, 0}, {R, .012f}, {R, H - .07f}, {R * .9f, H - .035f},
                                                          {R * .6f, H - .008f}, {.022f, H}}
                                       : std::vector<Vec2>{{R, 0}, {R, H - .05f}, {.022f, H}}, b.rs(), 1, o);
    b.dye = kBlack;
    b.cyl(M::Plastic, {0, 0, 0}, {0, .028f, 0}, R * 1.04f, R * 1.04f, b.rs(), 2);
    b.dye = {1, 1, 1};
    if (b.fine()) {
        // Instruction label wrapped around the front half.
        Builder::LatheOpts l; l.a0 = kPi * .1f; l.a1 = kPi * .9f;
        b.dye = kWhite;
        b.lathe(M::Plastic, at({}), {{R * 1.003f, H * .3f}, {R * 1.003f, H * .7f}}, b.rs(), 3, l);
        b.dye = {1, 1, 1};
    }
    // Brass valve, steel levers, gauge, safety pin.
    b.cyl(M::Bronze, {0, H - .004f, 0}, {0, H + .04f, 0}, .018f, .018f, b.rs(2), 4);
    b.box(M::Bronze, {0, H + .055f, 0}, {.018f, .02f, .026f}, 5);
    b.dye = kBlack;
    b.beam(M::Steel, {0, H + .06f, -.02f}, {0, H + .055f, -.13f}, .012f, .004f, 6, {1, 0, 0});
    b.beam(M::Steel, {0, H + .075f, -.02f}, {0, H + .11f, -.12f}, .012f, .004f, 6, {1, 0, 0});
    b.dye = {1, 1, 1};
    if (b.mid()) {
        b.cyl(M::Steel, {0, H + .055f, .026f}, {0, H + .055f, .04f}, .02f, .02f, b.rs(3), 7);
        if (b.fine()) {
            b.dye = kWhite;
            b.cyl(M::Plastic, {0, H + .055f, .04f}, {0, H + .055f, .041f}, .017f, .017f, 10, 8);
            b.dye = {1, 1, 1};
            b.cyl(M::Glass, {0, H + .055f, .041f}, {0, H + .055f, .043f}, .017f, .017f, 10, 9);
            b.torus(M::Steel, rotZ({.03f, H + .07f, 0}, kPi * .5f), .012f, .002f, 10, 4, 10);
        }
    }
    // Hose from the valve down the side to a nozzle clipped near the foot.
    std::vector<Vec3> hose{{.018f, H + .045f, .0f}, {.05f, H + .03f, .01f}, {R + .016f, H - .05f, .02f},
                           {R + .016f, H * .5f, .02f}, {R + .016f, H * .25f, .02f}};
    b.tube(M::Rubber, hose, {.007f}, b.mid() ? 6 : 4, 11);
    b.dye = kBlack;
    b.cyl(M::Plastic, hose.back(), hose.back() - Vec3{0, .05f, 0}, .011f, .008f, b.rs(3), 12);
    b.dye = {1, 1, 1};
    b.cylindrical = true;
    b.socket("grip", {0, H + .09f, -.08f}, {0, 1, 0});
    b.socket("nozzle", hose.back() - Vec3{0, .05f, 0}, {0, -1, 0});
}

void wheelbarrow(Builder& b) {
    const float L = b.v(1.45f, .06f), Rw = b.v(.2f, .08f), Tw = b.v(.34f, .08f);
    const Vec3 paint = b.hashUnit(1) < .5f ? Vec3{.25f, .6f, .3f} : Vec3{1.2f, .55f, .12f};
    // Pressed steel tray (outside and inside surfaces) with a rolled rim.
    const float yb = .36f, th = .26f, zt = -.02f;
    const Vec2 lo{Tw * .55f, .28f}, hi{Tw, .42f};
    b.dye = paint;
    frustum(b, M::Steel, {0, yb, zt}, th, lo, hi, 1, true, false);
    frustum(b, M::Steel, {0, yb + .006f, zt}, th - .006f, lo - Vec2{.006f, .006f}, hi - Vec2{.006f, .006f}, 1, true, false, true);
    if (b.mid()) {
        const float yr = yb + th;
        for (float s : {-1.f, 1.f}) {
            b.cyl(M::Steel, {-hi.x, yr, zt + s * hi.y}, {hi.x, yr, zt + s * hi.y}, .01f, .01f, b.rs(3), 2);
            b.cyl(M::Steel, {s * hi.x, yr, zt - hi.y}, {s * hi.x, yr, zt + hi.y}, .01f, .01f, b.rs(3), 2);
        }
    }
    b.dye = kGraphite;
    // Tubular frame: rails from the axle under the tray to the handles, two legs.
    const Vec3 wc{0, Rw, L * .5f - Rw};
    for (float s : {-1.f, 1.f}) {
        std::vector<Vec3> rail{{s * .07f, Rw, wc.z}, {s * .14f, yb - .03f, zt + lo.y}, {s * .2f, yb - .02f, zt - lo.y},
                               {s * .27f, .58f, -L * .5f + .05f}};
        b.tube(M::Steel, rail, {.016f}, b.rs(3), 3);
        b.beam(M::Steel, {s * .18f, yb - .03f, zt - lo.y + .05f}, {s * .2f, .03f, zt - lo.y - .02f}, .014f, .014f, 4, {1, 0, 0});
        b.dye = kBlack;
        b.box(M::Rubber, {s * .2f, .015f, zt - lo.y - .02f}, {.025f, .015f, .03f}, 5);
        b.cyl(M::Rubber, {s * .262f, .565f, -L * .5f + .1f}, {s * .275f, .585f, -L * .5f - .02f}, .02f, .02f, b.rs(3), 6);
        b.dye = kGraphite;
    }
    if (b.mid()) b.cyl(M::Steel, {-.2f, yb - .025f, zt - lo.y + .03f}, {.2f, yb - .025f, zt - lo.y + .03f}, .012f, .012f, b.rs(3), 7);
    // Wheel: pneumatic tire, steel rim, hub on the axle.
    b.dye = {1, 1, 1};
    b.cyl(M::Steel, wc - Vec3{.09f, 0, 0}, wc + Vec3{.09f, 0, 0}, .012f, .012f, b.rs(3), 8);
    b.torus(M::Rubber, rotZ(wc, kPi * .5f), Rw - .045f, .045f, b.fine() ? b.rs() * 2 : b.rs(), b.mid() ? 8 : 4, 9);
    b.cyl(M::Steel, wc - Vec3{.03f, 0, 0}, wc + Vec3{.03f, 0, 0}, Rw - .06f, Rw - .06f, b.rs(), 10);
    if (b.fine()) {
        b.cyl(M::Steel, wc - Vec3{.05f, 0, 0}, wc + Vec3{.05f, 0, 0}, .03f, .03f, 12, 11);
        for (int k = 0; k < 16; ++k) {
            const float a = kTwoPi * k / 16.f;
            for (float sx : {-1.f, 1.f})
                b.box(M::Rubber, wc + Vec3{sx * .03f, dm::sin(a) * (Rw - .007f), dm::cos(a) * (Rw - .007f)}, {.012f, .006f, .006f}, 12);
        }
    }
    b.socket("grip_left", {-.27f, .58f, -L * .5f + .05f}, {0, 0, -1});
    b.socket("grip_right", {.27f, .58f, -L * .5f + .05f}, {0, 0, -1});
    b.socket("load", {0, yb + .02f, zt}, {0, 1, 0});
}

void plasticCrate(Builder& b) {
    const float W = b.v(.4f, .06f), D = b.v(.3f, .06f), H = b.v(.3f, .08f), t = .007f;
    static const Vec3 kColors[4] = {{1.1f, .2f, .15f}, {.2f, .4f, 1.05f}, {.25f, .7f, .3f}, {1.2f, 1.f, .2f}};
    const Vec3 paint = kColors[static_cast<int>(b.hashUnit(1) * 4.f) & 3];
    b.dye = paint;
    b.box(M::Plastic, {0, .012f, 0}, {W * .5f - .01f, .006f, D * .5f - .01f}, 1);
    for (float s : {-1.f, 1.f}) {
        b.box(M::Plastic, {0, H * .5f + .003f, s * (D * .5f - t)}, {W * .5f, H * .5f - .003f, t}, 2);
        b.box(M::Plastic, {s * (W * .5f - t), H * .5f + .003f, 0}, {t, H * .5f - .003f, D * .5f - 2.f * t}, 2);
    }
    if (b.mid()) for (float s : {-1.f, 1.f}) {
        // Rolled rim and stacking feet.
        b.box(M::Plastic, {0, H - .008f, s * (D * .5f + .002f)}, {W * .5f + .004f, .008f, .004f}, 3);
        b.box(M::Plastic, {s * (W * .5f + .002f), H - .008f, 0}, {.004f, .008f, D * .5f}, 3);
        for (float sz : {-1.f, 1.f}) b.box(M::Plastic, {s * (W * .5f - .03f), .003f, sz * (D * .5f - .03f)}, {.025f, .003f, .025f}, 4);
    }
    if (b.fine()) {
        // Hand-hold slots, outside ribs and a bottle grid (3 x 4).
        b.dye = paint * .35f;
        for (float s : {-1.f, 1.f}) b.box(M::Plastic, {s * (W * .5f + .0005f), H - .045f, 0}, {.0015f, .015f, D * .2f}, 5);
        b.dye = paint;
        for (float s : {-1.f, 1.f}) for (int k = -3; k <= 3; ++k)
            b.box(M::Plastic, {k * W * .13f, H * .45f, s * (D * .5f + .003f)}, {.006f, H * .42f, .003f}, 6);
        for (int i = 1; i < 4; ++i) b.box(M::Plastic, {-W * .5f + W * i / 4.f, H * .32f, 0}, {.003f, H * .28f, D * .5f - 2.f * t}, 7);
        for (int i = 1; i < 3; ++i) b.box(M::Plastic, {0, H * .32f, -D * .5f + D * i / 3.f}, {W * .5f - 2.f * t, H * .28f, .003f}, 7);
    }
    b.dye = {1, 1, 1};
    b.socket("stack", {0, H, 0}, {0, 1, 0});
    b.socket("grip_left", {-W * .5f, H - .045f, 0}, {-1, 0, 0});
    b.socket("grip_right", {W * .5f, H - .045f, 0}, {1, 0, 0});
}

void streetLight(Builder& b) {
    const float H = b.v(5.f, .06f), reach = b.v(1.1f, .12f);
    b.dye = kGraphite;
    Builder::LatheOpts o; o.capStart = o.capEnd = true;
    b.lathe(M::Steel, at({}), b.mid() ? std::vector<Vec2>{{.2f, 0}, {.2f, .02f}, {.13f, .035f}, {.11f, .06f}, {.1f, .62f}, {.085f, .7f}}
                                      : std::vector<Vec2>{{.2f, 0}, {.11f, .05f}, {.085f, .7f}}, b.rs(), 1, o);
    if (b.fine()) {
        // Anchor bolts on the flange and a service door on the base.
        for (int k = 0; k < 4; ++k) {
            const float a = kTwoPi * (k + .5f) / 4.f;
            b.cyl(M::Steel, {.17f * dm::cos(a), .02f, .17f * dm::sin(a)}, {.17f * dm::cos(a), .045f, .17f * dm::sin(a)}, .012f, .012f, 6, 2);
        }
        b.box(M::Steel, {0, .38f, .101f}, {.045f, .12f, .004f}, 3);
        b.box(M::Steel, {0, .45f, .107f}, {.008f, .008f, .003f}, 3);
    }
    b.cyl(M::Steel, {0, .69f, 0}, {0, H - .15f, 0}, .085f, .055f, b.rs(), 4);
    // Arm: quarter bend into a slightly rising outreach.
    std::vector<Vec3> arm;
    const int n = b.fine() ? 10 : b.mid() ? 4 : 2;
    const float ra = .35f;
    for (int i = 0; i <= n; ++i) {
        const float a = kPi * .5f * i / n;
        arm.push_back({0, H - .2f + ra * dm::sin(a), ra * (1.f - dm::cos(a))});
    }
    arm.push_back({0, H + .2f, reach});
    b.tube(M::Steel, arm, {.04f}, b.rs(2), 5);
    // Luminaire head: aluminium housing with an LED panel facing down.
    const Vec3 hc{0, H + .2f, reach + .2f};
    b.dye = {1, 1, 1};
    const Frame hf = rotX(hc, .06f);
    b.obox(M::Aluminum, hf, {.14f, .04f, .3f}, 6);
    if (b.mid()) {
        b.dye = kGraphite;
        b.obox(M::Aluminum, Frame{hf.point({0, .045f, -.05f}), hf.x, hf.y, hf.z}, {.11f, .012f, .2f}, 7);
        b.dye = {1, 1, 1};
        if (b.fine()) for (int k = 0; k < 5; ++k)
            b.obox(M::Aluminum, Frame{hf.point({-.08f + k * .04f, .06f, -.05f}), hf.x, hf.y, hf.z}, {.004f, .008f, .17f}, 8);
    }
    b.obox(M::Lamp, Frame{hf.point({0, -.042f, .02f}), hf.x, hf.y, hf.z}, {.11f, .003f, .24f}, 9);
    if (b.fine()) b.obox(M::Glass, Frame{hf.point({0, -.047f, .02f}), hf.x, hf.y, hf.z}, {.115f, .002f, .245f}, 10);
    const Vec3 lp = hf.point({0, -.2f, .02f});
    electricLight(b, lp, 3.f, 16.f);
    b.socket("light", lp, {0, -1, 0});
    b.socket("base", {0, 0, 0}, {0, 1, 0});
}

void build(Builder& b, K kind) {
    switch (kind) {
    case K::Desk: desk(b); break;
    case K::OfficeChair: officeChair(b); break;
    case K::Sofa: sofa(b); break;
    case K::Bed: bed(b); break;
    case K::Bookcase: bookcase(b); break;
    case K::BarStool: barStool(b); break;
    case K::FlushDoor: flushDoor(b); break;
    case K::GlassDoor: glassDoor(b); break;
    case K::SlidingDoor: slidingDoor(b); break;
    case K::FloorHatch: floorHatch(b); break;
    case K::ClawHammer: clawHammer(b); break;
    case K::Wrench: wrench(b); break;
    case K::Screwdriver: screwdriver(b); break;
    case K::CordlessDrill: cordlessDrill(b); break;
    case K::StepLadder: stepLadder(b); break;
    case K::WheelieBin: wheelieBin(b); break;
    case K::OilDrum: oilDrum(b); break;
    case K::Jerrycan: jerrycan(b); break;
    case K::CardboardBox: cardboardBox(b); break;
    case K::Toolbox: toolbox(b); break;
    case K::DeskLamp: deskLamp(b); break;
    case K::FloorLamp: floorLamp(b); break;
    case K::PendantLamp: pendantLamp(b); break;
    case K::WallSconce: wallSconce(b); break;
    case K::WorkLight: workLight(b); break;
    case K::FilingCabinet: filingCabinet(b); break;
    case K::FireExtinguisher: fireExtinguisher(b); break;
    case K::Wheelbarrow: wheelbarrow(b); break;
    case K::PlasticCrate: plasticCrate(b); break;
    case K::StreetLight: streetLight(b); break;
    }
}

const KindEntry kKinds[kModernPropKindCount] = {
    {"desk", PropFamily::Furniture}, {"office_chair", PropFamily::Furniture}, {"sofa", PropFamily::Furniture},
    {"bed", PropFamily::Furniture}, {"bookcase", PropFamily::Furniture}, {"bar_stool", PropFamily::Furniture},
    {"flush_door", PropFamily::Door}, {"glass_door", PropFamily::Door}, {"sliding_door", PropFamily::Door},
    {"floor_hatch", PropFamily::Door},
    {"claw_hammer", PropFamily::Tool}, {"wrench", PropFamily::Tool}, {"screwdriver", PropFamily::Tool},
    {"cordless_drill", PropFamily::Tool}, {"step_ladder", PropFamily::Tool},
    {"wheelie_bin", PropFamily::Container}, {"oil_drum", PropFamily::Container}, {"jerrycan", PropFamily::Container},
    {"cardboard_box", PropFamily::Container}, {"toolbox", PropFamily::Container},
    {"desk_lamp", PropFamily::Lighting}, {"floor_lamp", PropFamily::Lighting}, {"pendant_lamp", PropFamily::Lighting},
    {"wall_sconce", PropFamily::Lighting}, {"work_light", PropFamily::Lighting},
    {"filing_cabinet", PropFamily::Furniture}, {"fire_extinguisher", PropFamily::Tool},
    {"wheelbarrow", PropFamily::Tool}, {"plastic_crate", PropFamily::Container},
    {"street_light", PropFamily::Lighting},
};
} // namespace

const char* modernPropKindName(ModernPropKind kind) { return kindName(kKinds, kModernPropKindCount, static_cast<int>(kind)); }
bool modernPropKindFromName(const char* name, ModernPropKind& out) {
    int i = 0;
    if (!kindFromName(kKinds, kModernPropKindCount, name, i)) return false;
    out = static_cast<ModernPropKind>(i);
    return true;
}
PropFamily modernPropFamilyOf(ModernPropKind kind) { return kindFamily(kKinds, kModernPropKindCount, static_cast<int>(kind)); }

bool generateModernProp(const ModernPropParams& p, ModernPropData& out, std::string* error) {
    const PropBuildParams bp = buildParams(p);
    const int k = static_cast<int>(p.kind);
    if (k < 0 || k >= kModernPropKindCount || !validBuildParams(bp)) return fail(error, "Invalid modern prop parameters");
    ModernPropData d;
    d.kind = p.kind;
    d.family = modernPropFamilyOf(p.kind);
    d.id = std::string("modern/") + propFamilyName(d.family) + "/" + modernPropKindName(p.kind);
    if (!generateWith(bp, d, error, [&](Builder& b) { build(b, p.kind); })) return false;
    out = std::move(d);
    return true;
}

} // namespace fuhglgraphics::procedural
