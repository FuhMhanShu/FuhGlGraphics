// Unit tests for P5 (no GL context): the CPU twins of the GPU culling — Hi-Z pyramid build
// (max depth, conservative odd sizes), the sphere-vs-Hi-Z occlusion test, the shadow caster
// culling (sphere swept along the light) and the effect registry entries.

#include "test_framework.hpp"

#include <fuhglgraphics/render/effects.hpp>
#include <fuhglgraphics/render/gpu_culling.hpp>
#include <fuhglgraphics/render/hardware_tier.hpp>
#include <fuhglgraphics/render/instance_batch.hpp>

#include <fuhgl/math.hpp>

#include <string>
#include <vector>

using namespace fuhglgraphics::render;

namespace {

fuhgl::math::Mat4 testViewProj() {
    // camera at (0, 0, 10) looking down -Z, 60 deg, square, near 0.1 far 100
    const fuhgl::math::Mat4 proj = fuhgl::math::perspective(fuhgl::math::radians(60.f), 1.f, 0.1f, 100.f);
    const fuhgl::math::Mat4 view = fuhgl::math::lookAt({0.f, 0.f, 10.f}, {0.f, 0.f, 0.f}, {0.f, 1.f, 0.f});
    return proj * view;
}

// window depth of a point straight ahead at distance d (perspective n = 0.1, f = 100)
float windowDepth(float d) {
    const float n = 0.1f, f = 100.f;
    const float ndc = (f + n) / (f - n) - 2.f * f * n / ((f - n) * d);
    return ndc * 0.5f + 0.5f;
}

} // namespace

void runGpuCullingTests() {
    // --- registry ---
    CHECK(std::string(effectName(Effect::OcclusionCulling)) == "occlusion culling");
    CHECK(std::string(effectName(Effect::ShadowCulling)) == "shadow culling");
    CHECK(!effectSupported(Effect::OcclusionCulling, 4, 2)); // compute
    CHECK(effectSupported(Effect::OcclusionCulling, 4, 3));
    CHECK(effectSupported(Effect::ShadowCulling, 3, 3));     // CPU
    CHECK(effectAllowedOnTier(Effect::OcclusionCulling, HardwareTier::Low));
    CHECK(effectAllowedOnTier(Effect::ShadowCulling, HardwareTier::Low));

    // --- pyramid sizes ---
    CHECK(HiZPyramid::levelCount(1, 1) == 1);
    CHECK(HiZPyramid::levelCount(8, 8) == 4);
    CHECK(HiZPyramid::levelCount(7, 3) == 3); // 7x3 -> 3x1 -> 1x1
    CHECK(HiZPyramid::levelCount(192, 108) == 8);

    // --- max reduction + conservative odd sizes: every level-0 texel is covered by the texel
    // that floor(p / 2^L) (clamped) selects, and that texel's depth is >= the source depth ---
    {
        const int W = 13, H = 7;
        std::vector<float> depth(static_cast<std::size_t>(W * H));
        for (int i = 0; i < W * H; ++i) depth[static_cast<std::size_t>(i)] = static_cast<float>((i * 37) % 101) / 101.f;
        const HiZCpu z = hizBuildCpu(depth.data(), W, H);
        CHECK(static_cast<int>(z.levels.size()) == HiZPyramid::levelCount(W, H));
        CHECK(z.w.back() == 1 && z.h.back() == 1);
        float mx = 0.f;
        for (float d : depth) mx = std::max(mx, d);
        CHECK(z.levels.back()[0] == mx);
        bool covered = true;
        for (std::size_t L = 0; L < z.levels.size(); ++L)
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const int tx = std::min(x >> L, z.w[L] - 1), ty = std::min(y >> L, z.h[L] - 1);
                    covered = covered && z.levels[L][static_cast<std::size_t>(ty * z.w[L] + tx)] >=
                                             depth[static_cast<std::size_t>(y * W + x)];
                }
        CHECK(covered);
    }

    // --- sphere vs Hi-Z: a full-screen wall at distance 5 (z = 5) ---
    {
        const fuhgl::math::Mat4 vp = testViewProj();
        const int W = 64, H = 64;
        std::vector<float> wall(static_cast<std::size_t>(W * H), windowDepth(5.f));
        const HiZCpu z = hizBuildCpu(wall.data(), W, H);
        CHECK(!hizSphereVisible({0.f, 0.f, 0.f, 1.f}, vp, z));   // 10 m away, behind the wall
        CHECK(!hizSphereVisible({2.f, 1.f, -20.f, 3.f}, vp, z)); // far behind
        CHECK(hizSphereVisible({0.f, 0.f, 6.f, 0.5f}, vp, z));   // in front of the wall
        CHECK(hizSphereVisible({0.f, 0.f, 4.5f, 1.f}, vp, z));   // straddles the wall
        CHECK(hizSphereVisible({0.f, 0.f, 10.f, 1.f}, vp, z));   // contains the camera
        // a hole in the wall (sky depth 1) keeps the sphere behind it visible
        std::vector<float> holed = wall;
        for (int y = 28; y < 36; ++y)
            for (int x = 28; x < 36; ++x) holed[static_cast<std::size_t>(y * W + x)] = 1.f;
        const HiZCpu zh = hizBuildCpu(holed.data(), W, H);
        CHECK(hizSphereVisible({0.f, 0.f, 0.f, 0.3f}, vp, zh));
        CHECK(!hizSphereVisible({4.f, 4.f, 0.f, 0.3f}, vp, zh)); // beside the hole: hidden
        // empty pyramid: never occludes
        CHECK(hizSphereVisible({0.f, 0.f, 0.f, 1.f}, vp, HiZCpu{}));
    }

    // --- shadow casters: sphere swept along the light travel direction must reach the view ---
    {
        const fuhgl::math::Mat4 vp = testViewProj();
        const fuhgl::math::Vec4 unit{0.f, 0.f, 0.f, 1.f};
        std::vector<fuhgl::math::Mat4> world = {
            fuhgl::math::translate({0.f, 0.f, 0.f}),     // 0: in view
            fuhgl::math::translate({0.f, 40.f, 0.f}),    // 1: high above the view, sun from above: shadow falls in
            fuhgl::math::translate({0.f, -40.f, 0.f}),   // 2: far below: its shadow goes further down
            fuhgl::math::translate({0.f, 0.f, 30.f}),    // 3: behind the camera, light travels -Z: shadow reaches in
            fuhgl::math::translate({300.f, 0.f, 0.f}),   // 4: far to the side, light straight down: no
        };
        std::vector<int> casters;
        InstanceBatch::cullShadowSpheres(vp, fuhgl::math::Vec3{0.f, -1.f, 0.f}, world.data(),
                                         static_cast<int>(world.size()), unit, casters);
        CHECK(casters.size() == 2 && casters[0] == 0 && casters[1] == 1);
        InstanceBatch::cullShadowSpheres(vp, {0.f, 0.f, -1.f}, world.data(), static_cast<int>(world.size()), unit, casters);
        bool has3 = false, has0 = false;
        for (int i : casters) {
            has0 = has0 || i == 0;
            has3 = has3 || i == 3; // behind the camera, its shadow is thrown forward into the view
        }
        CHECK(has0 && has3);
        // the swept set always contains the camera-visible set
        std::vector<int> vis;
        InstanceBatch::cullSpheres(vp, world.data(), static_cast<int>(world.size()), unit, vis);
        for (int i : vis) {
            bool in = false;
            for (int c : casters) in = in || c == i;
            CHECK(in);
        }
    }
}
