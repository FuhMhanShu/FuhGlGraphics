// Unit tests for P6 (no GL context): the CPU twins of the hair / cloth lighting, the UV tags,
// the plain weave, the PBD cloth simulation and the procedural garments.

#include "test_framework.hpp"

#include <fuhglgraphics/anim/cloth.hpp>
#include <fuhglgraphics/procedural/garment.hpp>
#include <fuhglgraphics/procedural/hairgen.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>
#include <fuhglgraphics/render/effects.hpp>
#include <fuhglgraphics/render/hair_cloth.hpp>

#include <cmath>

using namespace fuhglgraphics;
using fuhgl::math::Vec3;

namespace {

float maxc(const Vec3& v) { return std::fmax(v.x, std::fmax(v.y, v.z)); }

void testTagsAndRegistry() {
    render::Effect e;
    CHECK(render::effectFromName("hair shading", e) && e == render::Effect::HairShading);
    CHECK(render::effectFromName("cloth shading", e) && e == render::Effect::ClothShading);
    CHECK(render::isHairUv(render::kHairUvTag) && render::isHairUv(render::kHairUvTag + 1.f));
    CHECK(!render::isHairUv(0.f) && !render::isHairUv(1.f));
    CHECK(render::isClothUv(render::kClothUvTag) && render::isClothUv(render::kClothUvTag + 3.2f));
    CHECK(!render::isClothUv(render::kHairUvTag) && !render::isHairUv(render::kClothUvTag + 0.5f));
}

void testHairBsdf() {
    render::HairShadingSettings s;
    const Vec3 brown{0.12f, 0.06f, 0.03f};
    const Vec3 T{0.f, -1.f, 0.f};
    const Vec3 V{0.f, 0.f, 1.f};
    // finite, non-negative over many directions
    for (int i = 0; i < 64; ++i) {
        const float a = 0.37f * i, b = 0.21f * i;
        const Vec3 L = fuhgl::math::normalize(Vec3{std::sin(a) * std::cos(b), std::sin(b), std::cos(a) * std::cos(b)});
        const Vec3 f = render::hairBsdf(T, L, V, brown, s);
        CHECK(std::isfinite(f.x) && f.x >= 0.f && f.y >= 0.f && f.z >= 0.f);
    }
    // R: the primary highlight sits where the light mirrors the view about the fibre normal plane
    // (sinL + sinV ~ 2 shift) and is white; off that cone it fades
    {
        render::HairShadingSettings r = s;
        r.backlit = 0.f;
        r.scatter = 0.f;
        const Vec3 Lspec = fuhgl::math::normalize(Vec3{0.f, 2.f * s.shift, 1.f});
        const Vec3 Loff = fuhgl::math::normalize(Vec3{0.f, -0.8f, 0.6f});
        const Vec3 on = render::hairBsdf(T, Lspec, V, brown, r);
        const Vec3 off = render::hairBsdf(T, Loff, V, brown, r);
        CHECK(on.x > 4.f * off.x);
        CHECK(std::fabs(on.x - on.z) < 0.25f * on.x); // R is untinted
    }
    // TT: light from behind the hair (through the fibres) is much stronger with `backlit`, tinted
    {
        const Vec3 Lback = fuhgl::math::normalize(Vec3{0.f, 0.f, -1.f});
        render::HairShadingSettings noTT = s;
        noTT.backlit = 0.f;
        const Vec3 with = render::hairBsdf(T, Lback, V, brown, s);
        const Vec3 without = render::hairBsdf(T, Lback, V, brown, noTT);
        CHECK(with.x > without.x * 1.5f);
        CHECK(with.x > with.z); // transmission takes the fibre color
    }
    // multiple scattering: brighter albedo -> brighter, scatter 0 removes it
    {
        render::HairShadingSettings d = s;
        d.specular = 0.f;
        d.backlit = 0.f;
        const Vec3 L = fuhgl::math::normalize(Vec3{0.3f, 0.2f, 1.f});
        const Vec3 dark = render::hairBsdf(T, L, V, brown, d);
        const Vec3 blond = render::hairBsdf(T, L, V, {0.6f, 0.45f, 0.25f}, d);
        CHECK(maxc(blond) > 2.f * maxc(dark));
        d.scatter = 0.f;
        CHECK(maxc(render::hairBsdf(T, L, V, {0.6f, 0.45f, 0.25f}, d)) < 0.3f * maxc(blond));
    }
    // the tangent sign does not change the energy much (shift only)
    {
        const Vec3 L = fuhgl::math::normalize(Vec3{0.4f, 0.3f, 0.8f});
        const float a = maxc(render::hairBsdf(T, L, V, brown, s)), b = maxc(render::hairBsdf(T * -1.f, L, V, brown, s));
        CHECK(a > 0.f && b > 0.f && a < 4.f * b && b < 4.f * a);
    }
}

void testClothLighting() {
    // Charlie sheen: zero facing the half vector, rising toward grazing; normalized-ish
    CHECK(render::clothCharlieD(0.5f, 1.f) < 1e-4f);
    CHECK(render::clothCharlieD(0.5f, 0.2f) > render::clothCharlieD(0.5f, 0.8f));
    const Vec3 N{0.f, 0.f, 1.f};
    const Vec3 L = fuhgl::math::normalize(Vec3{0.f, 0.3f, 1.f});
    const float facing = render::clothSheen(N, L, fuhgl::math::normalize(Vec3{0.f, -0.1f, 1.f}), 0.5f);
    const float grazing = render::clothSheen(N, L, fuhgl::math::normalize(Vec3{0.f, -1.f, 0.08f}), 0.5f);
    CHECK(grazing > facing);
    CHECK(render::clothSheen(N, Vec3{0.f, 0.f, -1.f}, N, 0.5f) == 0.f); // light behind: none
    CHECK(std::isfinite(render::clothVisibility(0.f, 0.f)));
    // wrap: light reaches past the terminator, no energy gain facing the light
    CHECK(render::clothWrap(0.f, 0.35f) > 0.f);
    CHECK(render::clothWrap(1.f, 0.35f) <= 1.f);
    CHECK(render::clothWrap(-0.5f, 0.35f) == 0.f);
    CHECK_NEAR(render::clothWrap(0.6f, 0.f), 0.6f, 1e-6f);
}

void testWeave() {
    // in range, alternates warp / weft over a checker, periodic with 2 threads
    for (int i = 0; i < 50; ++i) {
        const float s = 0.173f * i, t = 0.311f * i;
        const float h = render::weaveHeight(s, t);
        CHECK(h >= 0.f && h <= 1.f);
        CHECK_NEAR(h, render::weaveHeight(s + 2.f, t), 1e-4f);
        CHECK_NEAR(h, render::weaveHeight(s, t + 2.f), 1e-4f);
    }
    // warp on top at (0.5, 0.5) (thread centre high), weft on top in the next cell
    CHECK(render::weaveHeight(0.5f, 0.5f) > 0.9f);
    CHECK(render::weaveHeight(1.5f, 0.5f) > 0.9f);
    CHECK(render::weaveHeight(0.5f, 0.02f) > render::weaveHeight(0.02f, 0.5f)); // warp runs along t
    // fade: full when a thread spans pixels, gone below a pixel
    CHECK_NEAR(render::weaveFade(0.1f), 1.f, 1e-6f);
    CHECK_NEAR(render::weaveFade(1.2f), 0.f, 1e-6f);
    CHECK(render::weaveFade(0.5f) > 0.f && render::weaveFade(0.5f) < 1.f);
}

// a flat sheet pinned along its top edge
anim::ClothSim sheet(int rows, int cols, float sp) {
    std::vector<Vec3> p;
    std::vector<unsigned char> pin;
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            p.push_back({static_cast<float>(c) * sp, 2.f, static_cast<float>(r) * sp}); // horizontal
            pin.push_back(r == 0 ? 1 : 0);
        }
    anim::ClothSim s;
    s.init(p, rows, cols, false, pin);
    return s;
}

void testClothSim() {
    // pins hold, the sheet falls, structural stretch stays small
    {
        anim::ClothSim s = sheet(10, 8, 0.05f);
        const Vec3 pin0 = s.positions()[3];
        s.params.damping = 0.9f; // come to rest quickly
        s.settle(4.f);
        CHECK_NEAR(fuhgl::math::length(s.positions()[3] - pin0), 0.f, 1e-6f);
        CHECK_NEAR(s.positions().back().y, 2.f - 0.45f, 0.04f); // hangs straight down
        CHECK(std::fabs(s.positions().back().z) < 0.08f);
        CHECK(s.maxStretch() < 0.06f);
        for (const Vec3& p : s.positions()) CHECK(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
    }
    // deterministic
    {
        anim::ClothSim a = sheet(6, 6, 0.05f), b = sheet(6, 6, 0.05f);
        a.params.wind = b.params.wind = {1.f, 0.f, 0.5f};
        a.settle(1.f);
        b.settle(1.f);
        bool same = true;
        for (std::size_t i = 0; i < a.positions().size(); ++i) same = same && a.positions()[i] == b.positions()[i];
        CHECK(same);
    }
    // disabled sims do not move
    {
        anim::ClothSim s = sheet(4, 4, 0.05f);
        s.enabled = false;
        const Vec3 p = s.positions().back();
        s.step(1.f / 60.f);
        CHECK(s.positions().back() == p);
    }
    // collision: a sheet dropped on a sphere SDF and on a capsule never ends inside
    {
        anim::ClothSim s = sheet(12, 12, 0.04f);
        s.params.thickness = 0.01f;
        for (int i = 0; i < 12; ++i) s.positions()[static_cast<std::size_t>(i)].y = 2.f; // pinned row stays
        const Vec3 c{0.22f, 1.75f, 0.3f};
        s.setSdf([c](const Vec3& p) { return fuhgl::math::length(p - c) - 0.15f; });
        s.capsules.push_back({{-1.f, 1.5f, 0.35f}, {1.f, 1.5f, 0.35f}, 0.05f, 0.05f});
        s.settle(2.f);
        CHECK(s.maxPenetration() < 0.004f);
    }
    // baked SDF grid matches the analytic SDF inside the box and stays positive outside
    {
        auto sphere = [](const Vec3& p) { return fuhgl::math::length(p) - 0.3f; };
        const anim::ClothSdfGrid g = anim::ClothSdfGrid::bake(sphere, {-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}, 0.02f);
        for (int i = 0; i < 40; ++i) {
            const Vec3 p{std::sin(1.3f * i) * 0.45f, std::cos(0.7f * i) * 0.45f, std::sin(0.4f * i) * 0.45f};
            CHECK_NEAR(g(p), sphere(p), 0.01f);
        }
        CHECK(g({2.f, 0.f, 0.f}) > 1.f);
    }
    // mesh: double-sided, closed tubes get a seam column
    {
        anim::ClothSim s = sheet(3, 4, 0.1f);
        std::vector<fuhgl::math::Vec2> uv(12, fuhgl::math::Vec2{0.f, 0.f});
        fuhgl::render::MeshData m;
        s.writeMesh(m, uv, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f});
        CHECK(m.vertexCount() == 24);
        CHECK(m.indices.size() == static_cast<std::size_t>(2 * 2 * 3 * 2 * 3));
    }
}

void testGarments() {
    namespace pg = procedural;
    pg::HumanTraits t;
    const pg::HumanBlueprint bp = pg::deriveHumanBlueprint(t, 3u);
    const pg::Skeleton skel = pg::buildHumanSkeleton(bp);
    const pg::Anatomy an = pg::deriveHumanAnatomy(bp);
    const pg::AnatomyField field(skel, an);
    for (pg::GarmentKind kind : {pg::GarmentKind::Skirt, pg::GarmentKind::Cloak}) {
        pg::GarmentParams gp;
        gp.kind = kind;
        gp.spacing = 0.06f;      // coarse: fast test
        gp.settleSeconds = 0.75f;
        const pg::Garment g = pg::generateGarment(skel, bp, field, gp);
        CHECK(g.sim.particleCount() > 20);
        CHECK(g.mesh.vertexCount() > 0 && !g.mesh.indices.empty());
        CHECK(g.sim.maxPenetration() < 0.01f);
        CHECK(g.sim.maxStretch() < 0.15f);
        CHECK(g.pinJoint >= 0);
        // every vertex carries the cloth tag
        bool tagged = true;
        for (std::size_t i = 0; i < g.mesh.vertexCount(); ++i) tagged = tagged && render::isClothUv(g.mesh.vertices[i * 11 + 9]);
        CHECK(tagged);
        // garment hangs below its pinned edge and stays near the body
        float minY = 1e9f, maxY = -1e9f;
        for (const Vec3& p : g.sim.positions()) {
            minY = std::fmin(minY, p.y);
            maxY = std::fmax(maxY, p.y);
            CHECK(std::fabs(p.x) < 0.8f && std::fabs(p.z) < 0.8f);
        }
        CHECK(maxY - minY > 0.3f);
    }
    // the generated hair carries the hair tag
    {
        pg::HumanBlueprint hb = bp;
        hb.strandHair = true;
        const pg::HumanLook look = pg::deriveHumanLook(t, 3u);
        const fuhgl::render::MeshData h = pg::generateHair(skel, hb, look, an, {}, 3u);
        bool tagged = h.vertexCount() > 0;
        for (std::size_t i = 0; i < h.vertexCount(); ++i) tagged = tagged && render::isHairUv(h.vertices[i * 11 + 9]);
        CHECK(tagged);
    }
}

} // namespace

void runHairClothTests() {
    testTagsAndRegistry();
    testHairBsdf();
    testClothLighting();
    testWeave();
    testClothSim();
    testGarments();
}
