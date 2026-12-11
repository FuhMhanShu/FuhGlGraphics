// Unit tests for the G22 wetness/rain pure helpers (no GL context needed): the deterministic
// puddle-noise mask, the combined wetness factor, and the roughness/albedo modulation —
// mirrors of the GLSL in kLightFragWetness.

#include "test_framework.hpp"

#include <fuhglgraphics/render/effects.hpp>
#include <fuhglgraphics/render/wetness.hpp>

#include <cmath>

using namespace fuhglgraphics::render;

void runWetnessTests() {
    // --- effect registry: G22 present ---
    {
        CHECK(kEffectCount == 37); // + Weathering (G31), ComicLook (G40)
        Effect e;
        CHECK(effectFromName("wetness", e) && e == Effect::Wetness);
        CHECK(effectSupported(Effect::Wetness, 3, 3));
    }

    // --- hash / noise / puddle mask: deterministic, in range ---
    {
        const fuhgl::math::Vec2 p{3.7f, -2.1f};
        CHECK(wetnessHash(p, 42u) == wetnessHash(p, 42u));
        for (int i = 0; i < 64; ++i) {
            const fuhgl::math::Vec2 q{0.37f * i, -1.13f * i};
            const float h = wetnessHash(q, 7u);
            CHECK(h >= 0.f && h <= 1.f);
            const float n = wetnessNoise(q, 3.5f, 2024u);
            CHECK(n >= 0.f && n <= 1.f);
            const float m = wetnessPuddleMask(q, 3.5f, 0.7f);
            CHECK(m >= 0.f && m <= 1.f);
        }
        CHECK(wetnessNoise({1.f, 2.f}, 3.5f, 9u) == wetnessNoise({1.f, 2.f}, 3.5f, 9u));
        // puddleStrength 0 -> flat film (mask 1 everywhere); 1 -> only low-noise spots
        CHECK_NEAR(wetnessPuddleMask({5.f, 5.f}, 3.5f, 0.f), 1.f, 1e-6f);
        float minM = 1.f, maxM = 0.f;
        for (int i = 0; i < 128; ++i) {
            const float m = wetnessPuddleMask({0.31f * i, 0.17f * i}, 3.5f, 1.f);
            minM = std::min(minM, m);
            maxM = std::max(maxM, m);
        }
        CHECK(minM >= 0.f && maxM <= 1.f);
        CHECK(minM < 0.2f && maxM > 0.8f); // the mask actually varies
    }

    // --- wetness factor: up-facing only, bounded ---
    {
        // side-facing surface (ndotUp = 0) stays dry
        CHECK_NEAR(wetnessFactor(0.9f, 0.7f, 0.f, 1.f), 0.f, 1e-6f);
        // fully up-facing, flat film -> the amount
        CHECK_NEAR(wetnessFactor(0.9f, 0.f, 1.f, 1.f), 0.9f, 1e-6f);
        // puddle mask scales it down
        CHECK(wetnessFactor(0.9f, 1.f, 1.f, 0.2f) < wetnessFactor(0.9f, 0.f, 1.f, 1.f));
        // clamping
        CHECK_NEAR(wetnessFactor(5.f, 0.f, 1.f, 1.f), 1.f, 1e-6f);
        CHECK_NEAR(wetnessFactor(-1.f, 0.f, 1.f, 1.f), 0.f, 1e-6f);
    }

    // --- roughness / albedo modulation ---
    {
        // roughness decreases monotonically toward 0.06
        float prev = 1.f;
        for (int i = 0; i <= 10; ++i) {
            const float w = i / 10.f;
            const float r = wetnessRoughness(0.9f, w);
            CHECK(r <= prev + 1e-6f);
            CHECK(r >= 0.06f - 1e-6f);
            prev = r;
        }
        CHECK_NEAR(wetnessRoughness(0.9f, 1.f), 0.06f, 1e-6f);
        CHECK_NEAR(wetnessRoughness(0.9f, 0.f), 0.9f, 1e-6f);
        // albedo scale in [0.65, 1]
        CHECK_NEAR(wetnessAlbedoScale(1.f), 0.65f, 1e-6f);
        CHECK_NEAR(wetnessAlbedoScale(0.f), 1.f, 1e-6f);
        CHECK(wetnessAlbedoScale(0.5f) > 0.65f && wetnessAlbedoScale(0.5f) < 1.f);
    }

    // --- G38 bridge waterline band (mirror of applyBridgeWaterline in the lighting pass) ---
    {
        const float wl = 3.0f; // water level (world y)
        // at/just above the waterline the band is ~1, far above it fades to 0
        CHECK_NEAR(bridgeWaterlineBand(wl + 0.01f, wl), 1.f, 1e-6f);
        CHECK_NEAR(bridgeWaterlineBand(wl + 5.f, wl), 0.f, 1e-6f);
        // monotonic decrease over the band
        float prev = 2.f;
        for (int i = 0; i <= 20; ++i) {
            const float b = bridgeWaterlineBand(wl + 0.05f + 1.05f * i / 20.f, wl);
            CHECK(b <= prev + 1e-6f);
            CHECK(b >= 0.f && b <= 1.f);
            prev = b;
        }
        // roughness: wet (glossy 0.08) at the waterline, unchanged far above
        CHECK_NEAR(bridgeWaterlineRoughness(0.8f, 1.f, 1.f), 0.08f, 1e-6f);
        CHECK_NEAR(bridgeWaterlineRoughness(0.8f, 0.f, 1.f), 0.8f, 1e-6f);
        CHECK(bridgeWaterlineRoughness(0.8f, 0.5f, 1.f) < 0.8f);
        // strength scales the effect
        CHECK_NEAR(bridgeWaterlineRoughness(0.8f, 1.f, 0.f), 0.8f, 1e-6f);
        // albedo darkens up to 45 % at the waterline
        CHECK_NEAR(bridgeWaterlineAlbedoScale(1.f, 1.f), 0.55f, 1e-6f);
        CHECK_NEAR(bridgeWaterlineAlbedoScale(0.f, 1.f), 1.f, 1e-6f);
    }
    // --- G38 surface-dependent wetness: sealed ground mirrors, grass stays matte ---
    {
        const fuhgl::math::Vec3 grey{0.35f, 0.33f, 0.31f};   // cobblestone
        const fuhgl::math::Vec3 grass{0.18f, 0.32f, 0.10f};  // meadow
        const fuhgl::math::Vec3 soil{0.32f, 0.24f, 0.16f};   // dirt road
        CHECK(wetnessVegetation(grass) > 0.9f);
        CHECK(wetnessVegetation(grey) < 0.01f);
        CHECK(wetnessVegetation(soil) < 0.01f);
        // heavy rain on flat ground, inside a puddle hollow (noise 0.9) and outside (0.2)
        const WetResult cobblePud = wetSurfaceResponse(grey, 0.85f, WetSurface::sealed(), 1.f, 1.f, 0.9f, 1.f);
        const WetResult cobble = wetSurfaceResponse(grey, 0.85f, WetSurface::sealed(), 1.f, 1.f, 0.2f, 1.f);
        const WetResult meadow = wetSurfaceResponse(grass, 0.9f, WetSurface::sealed(), 1.f, 1.f, 0.9f, 1.f);
        const WetResult dirt = wetSurfaceResponse(soil, 0.9f, WetSurface::porous(), 1.f, 1.f, 0.2f, 1.f);
        CHECK(cobblePud.puddle > 0.9f && cobblePud.roughness < 0.05f); // standing water = mirror
        CHECK(cobble.puddle < 0.01f && cobble.roughness < 0.15f);      // wet film = glossy
        CHECK(meadow.puddle == 0.f);                                    // vegetation: no puddles
        CHECK(meadow.roughness > 0.6f);                                 // ... and stays matte
        CHECK(dirt.roughness > 0.5f);                                   // porous: soaks up
        CHECK(dirt.albedo.x < soil.x * 0.5f);                           // ... but darkens strongly
        // drizzle: no puddles yet; dry slot: no change; walls (N.y = 0): no film
        CHECK(wetSurfaceResponse(grey, 0.85f, WetSurface::sealed(), 0.2f, 1.f, 0.9f, 1.f).puddle == 0.f);
        const WetResult dryR = wetSurfaceResponse(grey, 0.85f, WetSurface::dry(), 1.f, 1.f, 0.9f, 1.f);
        CHECK_NEAR(dryR.roughness, 0.85f, 1e-6f);
        CHECK_NEAR(dryR.albedo.x, grey.x, 1e-6f);
        CHECK(wetSurfaceResponse(grey, 0.85f, WetSurface::sealed(), 1.f, 0.f, 0.9f, 1.f).film == 0.f);
        // default slot = the classic film (gloss 1)
        CHECK(WetSurface{}.gloss == 1.f && WetSurface{}.puddle == 1.f);
    }
}
