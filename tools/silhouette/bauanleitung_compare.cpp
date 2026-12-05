// Compare the human body with the "Koerper_Bauanleitung" measurement sheet (Koerper_Masse.json):
// joint heights, trunk cross sections (half width / half depth) and limb radii, all scaled to
// the reference stature. Arms are posed to the sheet's A-pose (40 deg from vertical).
// Usage: bauanleitung_compare m|f  -> prints "key value" lines (metres, scaled to the sheet)
#include <fuhglgraphics/procedural/humangen.hpp>
#include <fuhglgraphics/procedural/creaturegen.hpp>
#include <cmath>
#include <cstdio>
#include <string>
namespace pg = fuhglgraphics::procedural;
using V = fuhgl::math::Vec3;
static int findJoint(const pg::Skeleton& s, const std::string& nm) {
    for (int i = 0; i < s.jointCount(); ++i)
        if (s.nodes[static_cast<std::size_t>(i)].name == nm) return i;
    return -1;
}
int main(int argc, char** argv) {
    const bool male = argc > 1 && argv[1][0] == 'm';
    pg::HumanTraits t;
    t.sex = male ? pg::Sex::Male : pg::Sex::Female;
    t.ageYears = male ? 30.f : 28.f;
    auto bp = pg::deriveHumanBlueprint(t, male ? 5u : 11u);
    bp.hair = pg::HairStyle::Bald;
    auto rest = pg::buildHumanSkeleton(bp);
    const int n = rest.jointCount();
    std::vector<V> pose(n);
    for (int i = 0; i < n; ++i) pose[i] = rest.worldPos(i);
    // arms to 40 deg from vertical around the shoulder (in the frontal plane)
    for (const char* sn : {"shoulderL", "shoulderR"}) {
        const int sh = findJoint(rest, sn), el = findJoint(rest, sn[8] == 'L' ? "elbowL" : "elbowR");
        const V c = pose[sh], d0 = pose[el] - c;
        const float sx = c.x > 0 ? 1.f : -1.f;
        const float cur = std::atan2(sx * d0.x, -d0.y);
        const float a = sx * (0.698f - cur);
        for (int i = 0; i < n; ++i) {
            bool under = false;
            for (int j = rest.nodes[i].parent; j >= 0; j = rest.nodes[j].parent)
                if (j == sh) { under = true; break; }
            if (!under) continue;
            const V d = pose[i] - c;
            pose[i] = c + V{d.x * std::cos(a) - d.y * std::sin(a), d.x * std::sin(a) + d.y * std::cos(a), d.z};
        }
    }
    auto sk = pg::applyPose(rest, pose);
    auto an = pg::deriveHumanAnatomy(bp);
    if (argc > 2 && argv[2][0] == 'u') an.view = pg::AnatomyView::Muscles; // muscle layer only
    const float Href = male ? 1.795f : 1.675f, H = bp.stature, k = Href / H; // ours -> sheet
    const auto sdf = [&](V p) { return pg::anatomySdf(sk, an, p); };
    // extent of the skin from p along dir: the last inside point before a >= 1.5 cm gap (the
    // skin SDF leaves the bones out, so the centre may lie in a bone hole; a neighbouring limb
    // further out is not reached)
    const auto reach = [&](V p, V dir, float lim = 0.4f) {
        float last = 0.f;
        bool any = false;
        for (float s = 0.f; s < lim; s += 0.001f) {
            if (sdf(p + dir * s) < 0.f) { last = s; any = true; }
            else if (any && s - last > 0.015f) break;
        }
        return last;
    };
    const auto P = [&](const char* nm) { return pose[findJoint(rest, nm)]; };
    std::printf("stature %.3f headHeight %.3f\n", H * k, bp.headHeight * k);
    for (const char* j : {"head", "neck", "torso", "waist", "pelvis", "shoulderL", "elbowL", "wristL", "hipL", "kneeL", "ankleL"}) {
        const V p = P(j) * k;
        std::printf("joint %s %.3f %.3f %.3f\n", j, std::fabs(p.x), p.y, p.z);
    }
    // trunk: y (sheet units) -> half width, half depth around the depth centre
    for (int i = 0; i < 60; ++i) {
        const float ys = (male ? 0.80f : 0.75f) + i * 0.0125f, y = ys / k;
        if (ys > (male ? 1.53f : 1.42f)) break;
        const V c{0.f, y, 0.f};
        const float hw = 0.5f * (reach(c, {1, 0, 0}) + reach(c, {-1, 0, 0}));
        const float zf = reach(c, {0, 0, 1}), zb = reach(c, {0, 0, -1});
        std::printf("trunk %.3f %.3f %.3f %.3f\n", ys, hw * k, 0.5f * (zf + zb) * k, 0.5f * (zf - zb) * k);
    }
    // limbs: radius at t along the bone (mean of the in-plane and depth half extents)
    const auto limb = [&](const char* nm, const char* a, const char* b) {
        const V A = P(a), Bj = P(b), d = fuhgl::math::normalize(Bj - A);
        const V side = fuhgl::math::normalize(V{-d.y, d.x, 0.f});
        for (int i = 0; i <= 8; ++i) {
            const float tt = i / 8.f;
            const V c = A + (Bj - A) * (0.04f + 0.92f * tt);
                        const float w = 0.5f * (reach(c, side, 0.11f) + reach(c, side * -1.f, 0.11f));
            const float z = 0.5f * (reach(c, {0, 0, 1}, 0.15f) + reach(c, {0, 0, -1}, 0.15f));
            std::printf("limb %s %.3f %.3f %.3f\n", nm, tt, w * k, z * k);
        }
    };
    // front runs (sheet units) through the hip zone: where the trunk splits into the legs
    for (float ys = 0.98f; ys > 0.70f; ys -= 0.02f) {
        std::printf("row %.3f", ys);
        bool in = false;
        float x0 = 0.f;
        for (float x = -0.3f; x <= 0.3f; x += 0.002f) {
            const bool now = sdf(V{x / k, ys / k, -0.005f / k}) < 0.f;
            if (now && !in) x0 = x;
            if (!now && in) std::printf(" [%.3f %.3f]", x0, x);
            in = now;
        }
        std::printf("\n");
    }
    if (argc > 2 && argv[2][0] == 'z')
        for (float ys = 0.98f; ys > 0.70f; ys -= 0.02f) {
            std::printf("zrow %.3f ", ys);
            for (float z = -0.15f; z <= 0.15f; z += 0.01f) std::printf("%c", sdf(V{0.09f / k, ys / k, z / k}) < 0.f ? '#' : '.');
            std::printf("\n");
        }
    limb("oberarm", "shoulderL", "elbowL");
    limb("unterarm", "elbowL", "wristL");
    limb("oberschenkel", "hipL", "kneeL");
    limb("unterschenkel", "kneeL", "ankleL");
}
