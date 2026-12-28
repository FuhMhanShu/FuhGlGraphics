// Unit tests for P7 voxel GI (no GL context): grid placement and snapping, voxel lookup, the
// diffuse cone set, compositing, cone schedule / mip selection and the edge fade.

#include "test_framework.hpp"

#include <fuhgl/render/light.hpp>
#include <fuhglgraphics/render/effects.hpp>
#include <fuhglgraphics/render/hardware_tier.hpp>
#include <fuhglgraphics/render/voxel_gi.hpp>

#include <cmath>

using namespace fuhglgraphics::render;
using fuhgl::math::Vec3;
using fuhgl::math::Vec4;

void runVoxelGiTests() {
    // --- registry ---
    {
        Effect e;
        CHECK(effectFromName("voxel GI", e) && e == Effect::VoxelGi);
        CHECK(effectSupported(Effect::VoxelGi, 4, 3));
        CHECK(!effectSupported(Effect::VoxelGi, 3, 3));
        CHECK(!effectAllowedOnTier(Effect::VoxelGi, HardwareTier::Low));
        CHECK(effectAllowedOnTier(Effect::VoxelGi, HardwareTier::High));
    }
    // --- grid: centred, snapped to whole voxels, stable for small moves ---
    {
        const VoxelGrid g = voxelGridAround({1.3f, 2.f, -7.9f}, 32.f, 64);
        CHECK(g.resolution == 64);
        CHECK_NEAR(g.voxelSize, 0.5f, 1e-6f);
        CHECK_NEAR(g.extent(), 32.f, 1e-4f);
        for (float c : {g.origin.x, g.origin.y, g.origin.z}) CHECK_NEAR(std::fmod(std::fabs(c), 0.5f), 0.f, 1e-4f);
        int x, y, z;
        CHECK(voxelIndex(g, {1.3f, 2.f, -7.9f}, x, y, z));
        CHECK(x >= 31 && x <= 32 && y >= 31 && y <= 32 && z >= 31 && z <= 32); // camera in the middle
        const VoxelGrid g2 = voxelGridAround({1.4f, 2.1f, -7.8f}, 32.f, 64);
        CHECK(g2.origin == g.origin); // sub-voxel camera moves keep the grid
        const VoxelGrid g3 = voxelGridAround({1.9f, 2.f, -7.9f}, 32.f, 64);
        CHECK_NEAR(g3.origin.x - g.origin.x, 0.5f, 1e-5f); // one voxel further
        CHECK(!voxelIndex(g, g.origin - Vec3{0.01f, 0.f, 0.f}, x, y, z));
        CHECK(!voxelIndex(g, g.origin + Vec3{32.01f, 1.f, 1.f}, x, y, z));
        // centres round-trip
        const Vec3 c = voxelCenter(g, 5, 17, 60);
        CHECK(voxelIndex(g, c, x, y, z) && x == 5 && y == 17 && z == 60);
    }
    // --- diffuse cones: unit directions in the upper hemisphere, weights sum to pi, ---
    // --- symmetric (the five side cones cancel sideways), cos-weighted ---
    {
        const auto& cones = voxelDiffuseCones();
        float wsum = 0.f;
        Vec3 sum{0.f, 0.f, 0.f};
        for (const VoxelCone& k : cones) {
            CHECK_NEAR(fuhgl::math::length(k.dir), 1.f, 1e-5f);
            CHECK(k.dir.z > 0.f);
            wsum += k.weight;
            sum = sum + k.dir * k.weight;
        }
        CHECK_NEAR(wsum, 3.14159265f, 1e-5f);
        CHECK_NEAR(sum.x, 0.f, 1e-5f);
        CHECK_NEAR(sum.y, 0.f, 1e-5f);
        // uniform radiance L from every cone -> irradiance pi * L (Lambert)
        float E = 0.f;
        for (const VoxelCone& k : cones) E += k.weight * 2.f;
        CHECK_NEAR(E, 2.f * 3.14159265f, 1e-4f);
    }
    // --- compositing: front-to-back, opaque front hides the back ---
    {
        Vec4 acc{0.f, 0.f, 0.f, 0.f};
        voxelAccumulate(acc, {1.f, 0.f, 0.f, 1.f}); // opaque red
        voxelAccumulate(acc, {0.f, 1.f, 0.f, 1.f}); // hidden green
        CHECK_NEAR(acc.x, 1.f, 1e-6f);
        CHECK_NEAR(acc.y, 0.f, 1e-6f);
        CHECK_NEAR(acc.w, 1.f, 1e-6f);
        Vec4 half{0.f, 0.f, 0.f, 0.f};
        voxelAccumulate(half, {0.25f, 0.f, 0.f, 0.5f}); // premultiplied
        voxelAccumulate(half, {0.5f, 0.5f, 0.f, 0.5f});
        CHECK_NEAR(half.w, 0.75f, 1e-6f);
        CHECK_NEAR(half.x, 0.25f + 0.5f * 0.5f, 1e-6f);
    }
    // --- schedule: monotonic, starts one voxel out, geometric growth, bounded ---
    {
        const auto t = voxelConeSchedule(0.577f, 0.5f, 16.f);
        CHECK(!t.empty() && t.size() < 20);
        CHECK_NEAR(t.front(), 0.5f, 1e-6f);
        for (std::size_t i = 1; i < t.size(); ++i) CHECK(t[i] > t[i - 1]);
        CHECK(t.back() < 16.f);
        // narrow (glossy) cones take more, smaller steps
        CHECK(voxelConeSchedule(0.05f, 0.5f, 16.f).size() > t.size());
        CHECK_NEAR(voxelConeLod(0.5f, 0.5f, 7), 0.f, 1e-6f);
        CHECK_NEAR(voxelConeLod(2.f, 0.5f, 7), 2.f, 1e-6f);
        CHECK_NEAR(voxelConeLod(1000.f, 0.5f, 7), 6.f, 1e-6f);
        CHECK(voxelMipCount(64) == 7);
        CHECK(voxelMipCount(16) == 5);
    }
    // The sample schedule depends on the uniform grid spacing and cone footprint,
    // not on the number, order or sizes of scene objects. Scaling the regular grid
    // and trace distance by the same factor preserves sample count and mip levels.
    {
        const float aperture = 0.577f;
        const auto smallGrid = voxelConeSchedule(aperture, 0.25f, 8.f);
        const auto largeGrid = voxelConeSchedule(aperture, 0.5f, 16.f);
        CHECK(!smallGrid.empty() && smallGrid.size() == largeGrid.size());
        for (std::size_t i = 0; i < smallGrid.size() && i < largeGrid.size(); ++i) {
            CHECK_NEAR(2.f * smallGrid[i], largeGrid[i], 1e-5f);
            const float smallDiameter = std::fmax(0.25f, 2.f * aperture * smallGrid[i]);
            const float largeDiameter = std::fmax(0.5f, 2.f * aperture * largeGrid[i]);
            CHECK_NEAR(voxelConeLod(smallDiameter, 0.25f, 7),
                       voxelConeLod(largeDiameter, 0.5f, 7), 1e-5f);
        }
    }
    // --- edge fade: 1 in the middle, 0 at the boundary, smooth ---
    {
        const VoxelGrid g = voxelGridAround({0.f, 0.f, 0.f}, 20.f, 32);
        const Vec3 c = g.origin + Vec3{10.f, 10.f, 10.f};
        CHECK_NEAR(voxelEdgeFade(g, c), 1.f, 1e-6f);
        CHECK_NEAR(voxelEdgeFade(g, c + Vec3{5.f, 0.f, 0.f}), 1.f, 1e-6f);
        CHECK_NEAR(voxelEdgeFade(g, c + Vec3{10.f, 0.f, 0.f}), 0.f, 1e-6f);
        CHECK_NEAR(voxelEdgeFade(g, c + Vec3{0.f, 0.f, -15.f}), 0.f, 1e-6f);
        const float mid = voxelEdgeFade(g, c + Vec3{9.f, 0.f, 0.f});
        CHECK(mid > 0.f && mid < 1.f);
    }
    // --- what touches the grid, which lights reach it ---
    {
        const VoxelGrid g = voxelGridAround({0.f, 0.f, 0.f}, 20.f, 32);
        CHECK(voxelGridTouches(g, {0.f, 0.f, 0.f, 1.f}));
        CHECK(voxelGridTouches(g, {14.f, 0.f, 0.f, 5.f}));
        CHECK(!voxelGridTouches(g, {14.f, 0.f, 0.f, 2.f}));
        CHECK(!voxelGridTouches(g, {13.f, 13.f, 13.f, 4.f})); // a corner is further away than each side
        using fuhgl::render::Light;
        std::vector<Light> lights;
        for (int i = 0; i < 5; ++i) lights.push_back(Light::point({100.f - 20.f * float(i), 0.f, 0.f}, {1.f, 1.f, 1.f}, 1.f, 5.f));
        lights.push_back(Light::directional({0.f, -1.f, 0.f}, {1.f, 1.f, 1.f}, 1.f));
        CHECK((voxelLights(g, lights, 3) == std::vector<int>{3, 4, 5}));
        CHECK(voxelLights(g, lights, 16).size() == 6);
    }
}
