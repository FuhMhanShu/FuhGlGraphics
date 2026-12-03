// P3 — deterministic math layer: the unit tests (pure CPU, no GL).

#include "test_framework.hpp"

#include <fuhglgraphics/math/deterministic.hpp>

#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

namespace {

void testReferenceValues() {
    CHECK_NEAR(dmath::sin(0.5f), std::sin(0.5f), 1e-6f);
    CHECK_NEAR(dmath::cos(0.5f), std::cos(0.5f), 1e-6f);
    CHECK_NEAR(dmath::tan(0.5f), std::tan(0.5f), 1e-6f);
    CHECK_NEAR(dmath::asin(0.5f), std::asin(0.5f), 1e-6f);
    CHECK_NEAR(dmath::acos(0.5f), std::acos(0.5f), 1e-6f);
    CHECK_NEAR(dmath::atan(0.5f), std::atan(0.5f), 1e-6f);
    CHECK_NEAR(dmath::pow(2.f, 0.5f), std::pow(2.f, 0.5f), 1e-6f);
}

void testAccuracyVsLibm() {
    for (float v = -10.f; v <= 10.f; v += 0.05f) {
        const float s = dmath::sinDet(v), c = dmath::cosDet(v), t = dmath::tanDet(v);
        CHECK_NEAR(s, std::sin(v), 1e-5f);
        CHECK_NEAR(c, std::cos(v), 1e-5f);
        CHECK_NEAR(s * s + c * c, 1.f, 1e-5f);
    }
}

void testIdentityChecks() {
    for (float v = -40.f; v <= 40.f; v += 0.25f) {
        CHECK_NEAR(dmath::sinDet(v) * dmath::sinDet(v) + dmath::cosDet(v) * dmath::cosDet(v), 1.f, 1e-5f);
    }
}

} // namespace
