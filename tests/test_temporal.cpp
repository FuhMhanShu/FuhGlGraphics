// Unit tests for render::TemporalHistory (shared temporal state, CPU only): frame counter,
// reset bookkeeping, automatic camera-cut detection thresholds.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/render/temporal.hpp>

using namespace fuhglgraphics::render;
using fuhgl::math::Vec3;

void runTemporalTests() {
    TemporalConfig cfg;
    TemporalHistory h;
    CHECK(!h.valid() && h.frameIndex() == 0 && h.lastReset() == TemporalReset::None);

    // no history yet: observing never reports a cut, and a reset of an empty history is not counted
    CHECK(!h.observeCamera({0.f, 0.f, 0.f}, {0.f, 0.f, -1.f}, cfg));
    h.reset(TemporalReset::Resize);
    CHECK(h.resetCount(TemporalReset::Resize) == 0 && h.lastReset() == TemporalReset::None);

    // accumulate frames with a smoothly moving camera: no cut
    for (int i = 0; i < 10; ++i) {
        CHECK(!h.observeCamera({0.5f * static_cast<float>(i), 1.f, 0.f}, {0.05f * static_cast<float>(i), 0.f, -1.f}, cfg));
        h.setPrevViewProj(fuhgl::math::translate({static_cast<float>(i), 0.f, 0.f}));
        h.advance();
    }
    CHECK(h.valid() && h.frameIndex() == 10);
    CHECK_NEAR(h.prevViewProj()(3, 0), 9.f, 1e-6f);

    // teleport: distance above the limit -> CameraCut, history dropped, counted
    CHECK(h.observeCamera({500.f, 1.f, 0.f}, {0.2f, 0.f, -1.f}, cfg));
    CHECK(!h.valid() && h.frameIndex() == 0 && h.lastReset() == TemporalReset::CameraCut);
    CHECK(h.resetCount(TemporalReset::CameraCut) == 1);
    CHECK_NEAR(h.prevViewProj()(3, 0), 0.f, 1e-6f); // identity again

    // the new pose is the new baseline: continuing from there is not a cut
    h.advance();
    CHECK(!h.observeCamera({501.f, 1.f, 0.f}, {0.2f, 0.f, -1.f}, cfg));
    h.advance();

    // a turn of 30 degrees per frame is fine, a violent 120 degree turn is a cut
    CHECK(!h.observeCamera({501.f, 1.f, 0.f}, {0.5f, 0.f, -0.866f}, cfg)); // ~30 deg from -Z
    h.advance();
    CHECK(!h.observeCamera({501.f, 1.f, 0.f}, {1.f, 0.f, 0.f}, cfg));      // 60 deg more
    h.advance();
    CHECK(h.observeCamera({501.f, 1.f, 0.f}, {-0.5f, 0.f, 0.866f}, cfg));  // ~150 deg: cut
    CHECK(h.resetCount(TemporalReset::CameraCut) == 2 && h.frameIndex() == 0);

    // detection off: nothing is ever a cut
    TemporalConfig off;
    off.detectCuts = false;
    h.advance();
    CHECK(!h.observeCamera({9999.f, 0.f, 0.f}, {0.f, 0.f, 1.f}, off));
    CHECK(h.valid());

    // manual reset is counted even on an empty history (explicit user intent); others are not
    h.reset(TemporalReset::Manual);
    CHECK(!h.valid() && h.resetCount(TemporalReset::Manual) == 1);
    h.reset(TemporalReset::Manual);
    CHECK(h.resetCount(TemporalReset::Manual) == 2);
    h.reset(TemporalReset::Disabled);
    CHECK(h.resetCount(TemporalReset::Disabled) == 0);
}
