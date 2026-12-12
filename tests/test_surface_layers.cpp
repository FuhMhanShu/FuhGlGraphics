// Unit tests for P2 (no GL context): terrain layer weights (sum to 1, rock on slopes, mud low
// and wet, dirt patches), the height blend, the wear curvature and wear masks, the material-ID
// mask, and the effect registry entries.

#include "test_framework.hpp"

#include <fuhglgraphics/render/effects.hpp>
#include <fuhglgraphics/render/surface_layers.hpp>

#include <string>

using namespace fuhglgraphics::render;

void runSurfaceLayersTests() {
    // --- registry ---
    CHECK(std::string(effectName(Effect::TerrainLayers)) == "terrain layers");
    CHECK(std::string(effectName(Effect::SurfaceWear)) == "surface wear");
    {
        Effect e = Effect::Taa;
        CHECK(effectFromName("surface wear", e) && e == Effect::SurfaceWear);
        CHECK(effectSupported(Effect::TerrainLayers, 3, 3) && effectSupported(Effect::SurfaceWear, 3, 3));
    }

    const TerrainLayerSettings s;
    auto sum = [](fuhgl::math::Vec4 w) { return w.x + w.y + w.z + w.w; };
    // --- weights: always a partition of 1, all in [0, 1] ---
    for (int i = 0; i <= 10; ++i)
        for (int j = 0; j <= 4; ++j) {
            const auto w = terrainLayerWeights(i * 0.1f, j * 0.5f - 0.5f, j * 0.25f, 0.3f + 0.04f * i, 0.9f - 0.08f * i, s);
            CHECK_NEAR(sum(w), 1.f, 1e-5f);
            CHECK(w.x >= 0.f && w.y >= 0.f && w.z >= 0.f && w.w >= 0.f);
        }
    {
        const auto flatDry = terrainLayerWeights(0.f, 5.f, 0.2f, 0.5f, 0.2f, s);
        CHECK(flatDry.x > 0.9f);                                   // flat, high, dry, no patch: grass
        const auto cliff = terrainLayerWeights(0.7f, 5.f, 0.2f, 0.5f, 0.2f, s);
        CHECK(cliff.z > 0.99f);                                     // steep: rock
        const auto low = terrainLayerWeights(0.f, -0.2f, 0.2f, 0.5f, 0.2f, s);
        CHECK(low.w > 0.85f);                                       // below the mud level: mud
        const auto wet = terrainLayerWeights(0.f, 5.f, 0.95f, 0.5f, 0.2f, s);
        CHECK(wet.w > flatDry.w + 0.4f);                            // wet ground: mud
        const auto patch = terrainLayerWeights(0.f, 5.f, 0.2f, 0.5f, 0.9f, s);
        CHECK(patch.y > 0.5f);                                      // dirt patch
        const auto bank = terrainLayerWeights(0.18f, 5.f, 0.2f, 0.5f, 0.2f, s);
        CHECK(bank.y > flatDry.y + 0.3f);                           // eroded banks: dirt
        TerrainLayerSettings noDirt = s;
        noDirt.dirtAmount = 0.f;
        CHECK(terrainLayerWeights(0.f, 5.f, 0.2f, 0.5f, 0.9f, noDirt).y < 0.01f);
    }

    // --- height blend ---
    {
        const fuhgl::math::Vec4 w{0.5f, 0.5f, 0.f, 0.f};
        const auto b = terrainHeightBlend(w, {0.9f, 0.1f, 1.f, 1.f}, 0.1f);
        CHECK_NEAR(sum(b), 1.f, 1e-5f);
        CHECK(b.x > 0.99f);                     // the taller grass wins the 50/50 border
        CHECK(b.z == 0.f && b.w == 0.f);        // zero-weight layers never appear, however tall
        const auto soft = terrainHeightBlend(w, {0.55f, 0.45f, 0.f, 0.f}, 0.5f);
        CHECK(soft.x > 0.f && soft.y > 0.f);    // within the blend depth both mix
        const auto pure = terrainHeightBlend({0.f, 0.f, 1.f, 0.f}, {1.f, 1.f, 0.f, 1.f}, 0.2f);
        CHECK_NEAR(pure.z, 1.f, 1e-6f);
    }

    // --- curvature: sphere of radius R -> 1/R (convex), inside of the sphere -> -1/R ---
    {
        const float R = 2.f;
        const fuhgl::math::Vec3 nA = fuhgl::math::normalize(fuhgl::math::Vec3{-0.1f, 1.f, 0.f});
        const fuhgl::math::Vec3 nB = fuhgl::math::normalize(fuhgl::math::Vec3{0.1f, 1.f, 0.f});
        CHECK_NEAR(wearCurvature(nA, nB, nA * R, nB * R), 1.f / R, 1e-3f);
        CHECK_NEAR(wearCurvature(nA * -1.f, nB * -1.f, nA * R, nB * R), -1.f / R, 1e-3f);
        CHECK_NEAR(wearCurvature({0, 1, 0}, {0, 1, 0}, {0, 0, 0}, {1, 0, 0}), 0.f, 1e-6f); // flat
        CHECK(wearCurvature({0, 1, 0}, {0, 1, 0}, {1, 0, 0}, {1, 0, 0}) == 0.f);             // degenerate
    }

    // --- wear masks ---
    {
        const SurfaceWearSettings w;
        const float edgeCurv = 0.5f / w.radius;     // a hard edge sampled across the band
        const auto edge = surfaceWearMasks(edgeCurv, 1.f, 0.f, 0.8f, w);
        CHECK(edge.edge > 0.5f && edge.grime < 0.05f);
        const auto corner = surfaceWearMasks(-edgeCurv, 1.f, 0.f, 0.8f, w);
        CHECK(corner.grime > 0.4f && corner.edge == 0.f);
        const auto cavity = surfaceWearMasks(0.f, 0.2f, 0.f, 0.8f, w);
        CHECK(cavity.grime > 0.3f);                 // occluded flat cavity
        const auto flat = surfaceWearMasks(0.f, 1.f, 0.f, 0.8f, w);
        CHECK(flat.edge == 0.f && flat.grime == 0.f && flat.moss == 0.f && flat.dust == 0.f);
        const auto top = surfaceWearMasks(0.f, 1.f, 1.f, 0.9f, w);
        CHECK(top.moss > 0.2f);
        const auto topBare = surfaceWearMasks(0.f, 1.f, 1.f, 0.2f, w);
        CHECK(topBare.moss == 0.f && topBare.dust > 0.1f);
        SurfaceWearSettings none = w;
        none.edge = none.grime = none.moss = none.dust = 0.f;
        const auto z = surfaceWearMasks(edgeCurv, 0.f, 1.f, 1.f, none);
        CHECK(z.edge == 0.f && z.grime == 0.f && z.moss == 0.f && z.dust == 0.f);
    }

    // --- material mask ---
    CHECK(surfaceWearApplies(0, 0xFFFFFFFFu) && surfaceWearApplies(31, 0xFFFFFFFFu));
    CHECK(!surfaceWearApplies(32, 0xFFFFFFFFu));
    CHECK(surfaceWearApplies(3, 1u << 3) && !surfaceWearApplies(2, 1u << 3));
}
