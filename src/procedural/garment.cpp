// P6 garments: skirt and cloak grids fitted to the skin SDF, draped by anim::ClothSim.

#include <fuhglgraphics/procedural/garment.hpp>
#include <fuhglgraphics/render/hair_cloth.hpp>

#include <algorithm>
#include <cmath>
#include <memory>

namespace fuhglgraphics::procedural {

using fuhgl::math::Vec2;
using fuhgl::math::Vec3;

namespace {

int findNode(const Skeleton& s, const char* name) {
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
        if (s.nodes[static_cast<std::size_t>(i)].name == name) return i;
    return -1;
}

// horizontal direction of angle a around the body: a = 0 -> back (-z), increasing toward +x
Vec3 around(float a) { return {std::sin(a), 0.f, -std::cos(a)}; }

/// @brief Radius of the body's surface along horizontal `dir` from `center`: marching outward,
/// the first exit from the skin after entering it (so arms beside the torso and the far leg
/// are ignored). 0 when the ray never enters the body within `rMax` (gap between the legs).
float outerRadius(const AnatomyField& f, const Vec3& center, const Vec3& dir, float rMax) {
    const float step = 0.004f;
    float r = 0.f;
    while (r < rMax && f(center + dir * r) > 0.f) r += step; // enter (centre may be between the legs)
    if (r >= rMax) return 0.f;
    while (r < rMax && f(center + dir * r) <= 0.f) r += step; // exit
    float in = std::max(r - step, 0.f), out = r;
    for (int i = 0; i < 10; ++i) {
        const float m = 0.5f * (out + in);
        if (f(center + dir * m) > 0.f) out = m;
        else in = m;
    }
    return out;
}

void pushOut(const AnatomyField& f, Vec3& p, float clear) {
    for (int it = 0; it < 8; ++it) {
        const float d = f(p);
        if (d >= clear) return;
        Vec3 g = f.gradient(p, 0.004f);
        const float l = fuhgl::math::length(g);
        g = l > 1e-9f ? g / l : Vec3{0.f, 0.f, -1.f};
        p = p + g * (clear - d);
    }
}

} // namespace

std::vector<anim::ClothCapsule> bodyCapsules(const Skeleton& skel, float inflate) {
    std::vector<anim::ClothCapsule> out;
    for (const Skeleton::Prim& p : skel.prims()) {
        if (!p.capsule || p.carve || p.overlay) continue;
        if (p.layer != TissueLayer::Body && p.layer != TissueLayer::Muscle && p.layer != TissueLayer::Fat) continue;
        switch (p.part) {
            case BodyPart::Torso: case BodyPart::Neck: case BodyPart::LegUpper: case BodyPart::LegLower:
            case BodyPart::ArmUpper: case BodyPart::ArmLower:
                out.push_back({p.a, p.b, p.ra * std::max(p.ell.x, p.ell.z) + inflate, p.rb * std::max(p.ell.x, p.ell.z) + inflate});
                break;
            default: break;
        }
    }
    return out;
}

Garment generateGarment(const Skeleton& skel, const HumanBlueprint& bp, const AnatomyField& field,
                        const GarmentParams& gp) {
    Garment g;
    g.color = gp.color;
    g.lining = gp.lining;
    const float sp = std::clamp(gp.spacing, 0.015f, 0.2f);
    const float s = bp.stature / 1.75f;
    std::vector<Vec3> pos;
    std::vector<unsigned char> pinned;
    int rows = 0, cols = 0;
    bool wrap = false;
    if (gp.kind == GarmentKind::Skirt) {
        const int waist = findNode(skel, "waist"), pelvis = findNode(skel, "pelvis");
        const int knee = findNode(skel, "kneeL");
        if (waist < 0 || pelvis < 0) return g;
        g.pinJoint = waist;
        const Vec3 cw = skel.worldPos(waist), cp = skel.worldPos(pelvis);
        const float kneeY = knee >= 0 ? skel.worldPos(knee).y : cp.y * 0.55f;
        const float length = gp.length > 0.f ? gp.length : (cw.y - kneeY) + 0.12f * s;
        rows = std::max(3, static_cast<int>(std::round(length / sp)) + 1);
        const float r0 = 0.42f * s;
        // column count from the waist circumference
        float circ = 0.f;
        {
            const int probe = 48;
            Vec3 prev{};
            for (int k = 0; k <= probe; ++k) {
                const float a = 6.2831853f * static_cast<float>(k) / probe;
                const Vec3 q = cw + around(a) * (outerRadius(field, cw, around(a), r0) + gp.ease);
                if (k > 0) circ += fuhgl::math::length(q - prev);
                prev = q;
            }
        }
        cols = std::max(8, static_cast<int>(std::round(circ / sp)));
        wrap = true;
        std::vector<float> rPrev(static_cast<std::size_t>(cols), 0.f), arc0(static_cast<std::size_t>(cols), 0.f);
        const float hipY = cp.y;
        for (int r = 0; r < rows; ++r) {
            const float y = cw.y - static_cast<float>(r) * sp;
            const float t = std::clamp((cw.y - y) / std::max(cw.y - cp.y, 1e-3f), 0.f, 1.f);
            Vec3 c = cw + (cp - cw) * t;
            c.y = y;
            std::vector<float> rr(static_cast<std::size_t>(cols));
            for (int k = 0; k < cols; ++k) {
                const float a = 6.2831853f * static_cast<float>(k) / static_cast<float>(cols);
                float rad = outerRadius(field, c, around(a), r0) + gp.ease;
                if (r > 0) {
                    const float grow = y < hipY ? gp.flare * sp : 0.f;
                    rad = std::max(rad, rPrev[static_cast<std::size_t>(k)] + grow); // never narrows below the waist
                }
                rr[static_cast<std::size_t>(k)] = rad;
            }
            // smooth around (cloth bridges the gap between the legs)
            for (int pass = 0; pass < 2; ++pass) {
                std::vector<float> sm(rr);
                for (int k = 0; k < cols; ++k)
                    sm[static_cast<std::size_t>(k)] =
                        std::max(rr[static_cast<std::size_t>(k)],
                                 0.25f * rr[static_cast<std::size_t>((k + cols - 1) % cols)] + 0.5f * rr[static_cast<std::size_t>(k)] +
                                     0.25f * rr[static_cast<std::size_t>((k + 1) % cols)]);
                rr.swap(sm);
            }
            float arc = 0.f;
            Vec3 prevP{};
            for (int k = 0; k < cols; ++k) {
                const float a = 6.2831853f * static_cast<float>(k) / static_cast<float>(cols);
                const Vec3 p = c + around(a) * rr[static_cast<std::size_t>(k)];
                if (k > 0) arc += fuhgl::math::length(p - prevP);
                prevP = p;
                if (r == 0) arc0[static_cast<std::size_t>(k)] = arc;
                pos.push_back(p);
                pinned.push_back(r == 0 ? 1 : 0);
                // material coordinates of the waist row for every row (threads keep their place)
                g.uvs.push_back({arc0[static_cast<std::size_t>(k)] + render::kClothUvTag, static_cast<float>(r) * sp});
            }
            if (r == 0) g.seamU = arc + fuhgl::math::length(pos[0] - prevP);
            rPrev = rr;
        }
    } else {
        const int neck = findNode(skel, "neck"), shL = findNode(skel, "shoulderL");
        if (neck < 0 || shL < 0) return g;
        g.pinJoint = neck;
        const Vec3 cn = skel.worldPos(neck);
        const float topY = skel.worldPos(shL).y + 0.035f * s;
        const Vec3 c{cn.x, topY, cn.z};
        const float length = gp.length > 0.f ? gp.length : topY * 0.72f;
        rows = std::max(3, static_cast<int>(std::round(length / sp)) + 1);
        const float half = std::clamp(gp.cloakAngle, 0.3f, 3.1f);
        // top edge: on the trapezius / shoulders around the back
        const int probe = 64;
        std::vector<Vec3> edge;
        for (int k = 0; k <= probe; ++k) {
            const float a = -half + 2.f * half * static_cast<float>(k) / probe;
            Vec3 p = c + around(a) * (outerRadius(field, c, around(a), 0.4f * s) + gp.ease);
            edge.push_back(p);
        }
        std::vector<float> acc(edge.size(), 0.f);
        for (std::size_t k = 1; k < edge.size(); ++k) acc[k] = acc[k - 1] + fuhgl::math::length(edge[k] - edge[k - 1]);
        cols = std::max(6, static_cast<int>(std::round(acc.back() / sp)) + 1);
        std::vector<Vec3> top(static_cast<std::size_t>(cols));
        std::vector<float> topArc(static_cast<std::size_t>(cols));
        for (int k = 0; k < cols; ++k) { // resample the edge evenly by arc length
            const float target = acc.back() * static_cast<float>(k) / static_cast<float>(cols - 1);
            std::size_t j = 1;
            while (j + 1 < acc.size() && acc[j] < target) ++j;
            const float t = (target - acc[j - 1]) / std::max(acc[j] - acc[j - 1], 1e-6f);
            top[static_cast<std::size_t>(k)] = edge[j - 1] + (edge[j] - edge[j - 1]) * std::clamp(t, 0.f, 1.f);
            topArc[static_cast<std::size_t>(k)] = target;
        }
        for (int r = 0; r < rows; ++r)
            for (int k = 0; k < cols; ++k) {
                const Vec3 t = top[static_cast<std::size_t>(k)];
                Vec3 outDir{t.x - c.x, 0.f, t.z - c.z};
                const float ol = fuhgl::math::length(outDir);
                outDir = ol > 1e-6f ? outDir / ol : Vec3{0.f, 0.f, -1.f};
                const float drop = static_cast<float>(r) * sp;
                Vec3 p = t + Vec3{0.f, -drop, 0.f} + outDir * std::min(0.35f * drop, 0.1f * s);
                if (r > 0) pushOut(field, p, gp.ease + gp.cloth.thickness);
                pos.push_back(p);
                pinned.push_back(r == 0 ? 1 : 0);
                g.uvs.push_back({topArc[static_cast<std::size_t>(k)] + render::kClothUvTag, drop});
            }
    }
    g.sim.params = gp.cloth;
    g.sim.init(pos, rows, cols, wrap, pinned);
    {
        // bake the skin SDF around the garment (+ swing room) for fast, self-contained collision
        Vec3 lo = pos[0], hi = pos[0];
        for (const Vec3& p : pos) {
            lo = Vec3{std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = Vec3{std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
        const Vec3 m{0.2f * s, 0.25f * s, 0.2f * s};
        auto grid = std::make_shared<anim::ClothSdfGrid>(
            anim::ClothSdfGrid::bake([&field](const Vec3& p) { return field(p); }, lo - m, hi + Vec3{m.x, 0.05f, m.z}, 0.015f));
        g.sim.setSdf([grid](const Vec3& p) { return (*grid)(p); });
    }
    if (gp.settleSeconds > 0.f) {
        // drape without wind, then continue with the configured wind at runtime
        const Vec3 wind = g.sim.params.wind;
        g.sim.params.wind = Vec3{0.f, 0.f, 0.f};
        g.sim.settle(gp.settleSeconds);
        g.sim.params.wind = wind;
    }
    g.sim.writeMesh(g.mesh, g.uvs, g.color, g.lining, g.seamU);
    return g;
}

} // namespace fuhglgraphics::procedural
