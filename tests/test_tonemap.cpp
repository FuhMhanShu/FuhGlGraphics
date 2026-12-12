// Unit tests for the G23 tonemapping operators (no GL context needed): the enum/name
// round-trip and the pure CPU twins — ACES, Reinhard, Uncharted2, linear — ranges,
// monotonicity, black point, and the renderer wiring type.

#include "test_framework.hpp"

#include <fuhglgraphics/render/camera_exposure.hpp>
#include <fuhglgraphics/render/tonemap.hpp>

#include <cmath>

using namespace fuhglgraphics::render;

void runTonemapTests() {
    // --- enum + names ---
    {
        CHECK(kTonemapOperatorCount == 5);
        CHECK(std::string(tonemapOperatorName(TonemapOperator::Aces)) == "aces");
        CHECK(std::string(tonemapOperatorName(TonemapOperator::Reinhard)) == "reinhard");
        CHECK(std::string(tonemapOperatorName(TonemapOperator::Uncharted2)) == "uncharted2");
        CHECK(std::string(tonemapOperatorName(TonemapOperator::Linear)) == "linear");
        CHECK(std::string(tonemapOperatorName(TonemapOperator::Agx)) == "agx");
        for (int i = 0; i < kTonemapOperatorCount; ++i) {
            TonemapOperator back;
            CHECK(tonemapOperatorFromName(tonemapOperatorName(static_cast<TonemapOperator>(i)), back));
            CHECK(back == static_cast<TonemapOperator>(i));
        }
        TonemapOperator dummy;
        CHECK(!tonemapOperatorFromName("bogus", dummy));
    }

    // --- per-channel behavior ---
    {
        for (int op = 0; op < kTonemapOperatorCount; ++op) {
            const auto o = static_cast<TonemapOperator>(op);
            CHECK_NEAR(tonemapApply(o, 0.f), 0.f, 1e-6f);          // black stays black
            CHECK(tonemapApply(o, -1.f) == 0.f);                    // negatives clamped
            float prev = -1.f;
            for (int i = 0; i <= 100; ++i) {                        // monotone, in [0,1]
                const float x = i * 0.2f;                           // 0..20 HDR
                const float y = tonemapApply(o, x);
                CHECK(y >= 0.f && y <= 1.f + 1e-6f);
                CHECK(y >= prev - 1e-6f);
                prev = y;
            }
            CHECK(tonemapApply(o, 1000.f) <= 1.f + 1e-6f);          // huge HDR clamps
        }
        // Reinhard: x/(1+x) — at x=1 -> 0.5
        CHECK_NEAR(tonemapReinhard(1.f), 0.5f, 1e-6f);
        CHECK(tonemapReinhard(10.f) < 1.f);
        // ACES: mid-gray ~0.46-ish, brighter than Reinhard at high x (more contrast)
        CHECK(tonemapAces(1.f) > tonemapReinhard(1.f) - 0.1f);
        CHECK(tonemapAces(4.f) > tonemapReinhard(4.f));
        // Uncharted2 (white point 11.2) has a darker toe/mids than the ACES fit, still < 1 at huge x
        CHECK(tonemapUncharted2(0.18f) < tonemapAces(0.18f));
        CHECK(tonemapUncharted2(0.18f) >= 0.f);
        // linear is identity up to 1
        CHECK_NEAR(tonemapLinear(0.5f), 0.5f, 1e-6f);
        CHECK_NEAR(tonemapLinear(2.f), 1.f, 1e-6f);
    }

    // --- RGB overload ---
    {
        const auto c = tonemapApply(TonemapOperator::Reinhard, {1.f, 2.f, 4.f});
        CHECK_NEAR(c.x, 0.5f, 1e-6f);
        CHECK_NEAR(c.y, 2.f / 3.f, 1e-6f);
        CHECK_NEAR(c.z, 0.8f, 1e-6f);
    }

    // --- P1 AgX: gray stays gray, saturated highlights desaturate toward white ---
    {
        const auto g = tonemapAgx({0.18f, 0.18f, 0.18f});
        CHECK_NEAR(g.x, g.y, 2e-3f);
        CHECK_NEAR(g.y, g.z, 2e-3f);
        CHECK(g.x > 0.05f && g.x < 0.5f);
        CHECK(tonemapAgx({1000.f, 1000.f, 1000.f}).x > 0.97f);
        const auto hot = tonemapAgx({40.f, 4.f, 0.4f}); // bright fire: no pure-red clip
        CHECK(hot.x > hot.y && hot.y > hot.z);
        CHECK(hot.y > 0.3f);
        const auto z = tonemapAgx({0.f, 0.f, 0.f});
        CHECK(z.x < 1e-3f && z.y < 1e-3f && z.z < 1e-3f);
    }

    // --- P1 eye adaptation ---
    {
        // converges toward the target, never overshoots, rate depends on direction
        float v = 0.f;
        for (int i = 0; i < 600; ++i) v = adaptLogLuminance(v, 4.f, 1.f / 60.f, 3.f, 1.f);
        CHECK_NEAR(v, 4.f, 1e-3f);
        const float up = adaptLogLuminance(0.f, 1.f, 0.1f, 3.f, 1.f);
        const float down = adaptLogLuminance(0.f, -1.f, 0.1f, 3.f, 1.f);
        CHECK(up > 0.f && up < 1.f && down < 0.f && down > -1.f);
        CHECK(up > -down); // brightening adapts faster
        CHECK_NEAR(adaptLogLuminance(2.f, 5.f, 0.f, 3.f, 1.f), 2.f, 1e-6f); // dt 0: no change
        // frame-rate independent: 2 x 1/60 s == 1 x 1/30 s
        const float a = adaptLogLuminance(adaptLogLuminance(0.f, 3.f, 1.f / 60.f, 2.f, 2.f), 3.f, 1.f / 60.f, 2.f, 2.f);
        CHECK_NEAR(a, adaptLogLuminance(0.f, 3.f, 1.f / 30.f, 2.f, 2.f), 1e-5f);

        AutoExposure ae;
        CHECK_NEAR(autoExposureFactor(std::log2(0.18f), ae), 1.f, 1e-5f);  // already middle gray
        CHECK_NEAR(autoExposureFactor(std::log2(0.09f), ae), 2.f, 1e-4f);  // twice as dark -> x2
        CHECK_NEAR(autoExposureFactor(20.f, ae), std::exp2(ae.minEv), 1e-6f);   // clamped
        CHECK_NEAR(autoExposureFactor(-20.f, ae), std::exp2(ae.maxEv), 1e-3f);

        CHECK_NEAR(meteringWeight(0.5f, 0.5f), 1.f, 1e-6f);
        CHECK_NEAR(meteringWeight(0.f, 0.f), 0.25f, 1e-6f);
    }

    // --- P1 vignette ---
    {
        CHECK_NEAR(vignetteFactor(0.5f, 0.5f, 16.f / 9.f, 0.8f), 1.f, 1e-6f);
        CHECK_NEAR(vignetteFactor(0.f, 0.f, 16.f / 9.f, 0.8f), 0.2f, 1e-5f);
        CHECK_NEAR(vignetteFactor(1.f, 1.f, 1.f, 0.f), 1.f, 1e-6f);
        CHECK(vignetteFactor(0.75f, 0.5f, 1.f, 0.5f) > vignetteFactor(1.f, 0.5f, 1.f, 0.5f));
    }
}
