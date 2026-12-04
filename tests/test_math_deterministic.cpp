// P3 — deterministic math layer: unit tests (label "unit", pure CPU, no GL). Accuracy
// against the C library on the same machine (the layer must agree with libm to ~1e-6,
// only bit-identical *across machines*), identities, edge cases and self-consistency
// (repeated calls return bit-identical results — no hidden libm state).

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/math/deterministic.hpp>

#include <cmath>
#include <cstring>

namespace {

using namespace fuhglgraphics::math;

void testReferenceValues() {
    CHECK_NEAR(dmath::sin(0.5f), std::sin(0.5f), 1e-6f);
    CHECK_NEAR(dmath::cos(0.5f), std::cos(0.5f), 1e-6f);
    CHECK_NEAR(dmath::tan(0.5f), std::tan(0.5f), 1e-6f);
    CHECK_NEAR(dmath::asin(0.5f), std::asin(0.5f), 1e-6f);
    CHECK_NEAR(dmath::acos(0.5f), std::acos(0.5f), 1e-6f);
    CHECK_NEAR(dmath::atan(0.5f), std::atan(0.5f), 1e-6f);
    CHECK_NEAR(dmath::atan2(0.5f, 0.25f), std::atan2(0.5f, 0.25f), 1e-6f);
    CHECK_NEAR(dmath::exp(1.3f), std::exp(1.3f), 1e-6f);
    CHECK_NEAR(dmath::log(7.25f), std::log(7.25f), 1e-6f);
    CHECK_NEAR(dmath::pow(2.f, 0.5f), std::pow(2.f, 0.5f), 1e-5f);
    CHECK_NEAR(dmath::pow(1.05f, 3.7f), std::pow(1.05f, 3.7f), 1e-5f);
    CHECK_NEAR(dmath::sqrt(2.f), std::sqrt(2.f), 0.f);
    CHECK_NEAR(dmath::hypot(3.f, 4.f), std::hypot(3.f, 4.f), 1e-6f);
    CHECK_NEAR(dmath::cosh(1.5f), std::cosh(1.5f), 1e-6f);
}

void testAccuracyVsLibm() {
    for (float v = -10.f; v <= 10.f; v += 0.05f) {
        const float s = dmath::sin(v), c = dmath::cos(v);
        CHECK_NEAR(s, std::sin(v), 1e-6f);
        CHECK_NEAR(c, std::cos(v), 1e-6f);
        CHECK_NEAR(s * s + c * c, 1.f, 1e-6f);
        if (std::fabs(std::cos(v)) > 1e-2f) { // away from the poles; tan amplifies by 1/cos^2
            const float reference = std::tan(v);
            CHECK_NEAR(dmath::tan(v), reference, 1e-5f * (std::fabs(reference) + 1.f));
        }
    }
    for (float v = -0.99f; v <= 0.99f; v += 0.01f) {
        CHECK_NEAR(dmath::asin(v), std::asin(v), 1e-6f);
        CHECK_NEAR(dmath::acos(v), std::acos(v), 1e-6f);
    }
    for (float v = -12.f; v <= 12.f; v += 0.05f) {
        CHECK_NEAR(dmath::atan(v), std::atan(v), 1e-6f);
        CHECK_NEAR(dmath::exp(v), std::exp(v), 6e-6f * std::exp(std::fabs(v)));
        if (v > 0.f) CHECK_NEAR(dmath::log(v), std::log(v), 1e-6f);
    }
}

void testAtan2Quadrants() {
    const float kPi = dmath::kPi, kHalfPi = dmath::kHalfPi;
    CHECK_NEAR(dmath::atan2(1.f, 1.f), kPi * 0.25f, 1e-6f);
    CHECK_NEAR(dmath::atan2(1.f, -1.f), kPi * 0.75f, 1e-6f);
    CHECK_NEAR(dmath::atan2(-1.f, -1.f), -kPi * 0.75f, 1e-6f);
    CHECK_NEAR(dmath::atan2(-1.f, 1.f), -kPi * 0.25f, 1e-6f);
    CHECK_NEAR(dmath::atan2(2.f, 0.f), kHalfPi, 1e-6f);
    CHECK_NEAR(dmath::atan2(-2.f, 0.f), -kHalfPi, 1e-6f);
    CHECK_NEAR(dmath::atan2(0.f, 0.f), 0.f, 0.f);
    CHECK_NEAR(dmath::atan2(0.f, -1.f), kPi, 1e-6f);
}

void testEdgeCases() {
    CHECK_NEAR(dmath::sin(0.f), 0.f, 0.f);
    CHECK_NEAR(dmath::sin(dmath::kHalfPi), 1.f, 1e-6f);
    CHECK_NEAR(dmath::cos(0.f), 1.f, 0.f);
    CHECK_NEAR(dmath::cos(dmath::kPi), -1.f, 1e-6f);
    CHECK_NEAR(dmath::asin(1.f), dmath::kHalfPi, 0.f);
    CHECK_NEAR(dmath::asin(-1.f), -dmath::kHalfPi, 0.f);
    CHECK(dmath::asin(1.5f) != dmath::asin(1.5f)); // NaN outside [-1, 1]
    CHECK_NEAR(dmath::exp(0.f), 1.f, 0.f);
    CHECK_NEAR(dmath::log(1.f), 0.f, 0.f);
    CHECK(std::isinf(dmath::log(0.f)));
    CHECK(dmath::log(-1.f) != dmath::log(-1.f)); // NaN for negative arguments
    CHECK_NEAR(dmath::pow(2.f, 10.f), 1024.f, 1e-2f);
    CHECK_NEAR(dmath::pow(0.f, 3.f), 0.f, 0.f);
    CHECK_NEAR(dmath::pow(5.f, 0.f), 1.f, 0.f);
    // periodicity: arguments beyond one period still land in [-pi, pi] (small multiples:
    // the float ARGUMENT itself must stay exact — 1000 periods would lose 2e-4 in the input)
    CHECK_NEAR(dmath::sin(dmath::kTwoPi * 8.f + 0.25f), dmath::sin(0.25f), 1e-6f);
    CHECK_NEAR(dmath::cos(dmath::kTwoPi * 8.f + 0.25f), dmath::cos(0.25f), 1e-6f);
}

void testSymmetriesAndMonotonicity() {
    for (float v = -3.f; v <= 3.f; v += 0.1f) {
        CHECK_NEAR(dmath::sin(-v), -dmath::sin(v), 1e-6f); // odd
        CHECK_NEAR(dmath::cos(-v), dmath::cos(v), 1e-6f);  // even
        CHECK_NEAR(dmath::atan(-v), -dmath::atan(v), 1e-6f);
    }
    float previous = -1.f;
    for (float v = -2.f; v <= 2.f; v += 0.01f) {
        const float e = dmath::exp(v);
        CHECK(e > previous); // strictly increasing
        previous = e;
    }
    for (float v = -8.f; v <= 8.f; v += 0.25f) {
        CHECK_NEAR(dmath::cosh(v), dmath::cosh(-v), 1e-6f * dmath::cosh(-v)); // even
        CHECK_NEAR(dmath::hypot(v, 0.5f), dmath::hypot(-v, 0.5f), 1e-6f);     // even in x
        CHECK_NEAR(dmath::hypot(v, 0.5f), dmath::hypot(0.5f, v), 1e-6f);       // symmetric
    }
}

void testHypotRange() {
    // the scaled form must stay finite where the naive sqrt(x^2 + y^2) overflows, and
    // must not underflow to 0 for tiny operands (the generators compare distances)
    CHECK_NEAR(dmath::hypot(1e30f, 1e30f) / 1e30f, 1.41421356f, 1e-5f);
    CHECK(dmath::hypot(3e38f, 3e38f) > 3e38f);
    CHECK(dmath::hypot(1e-30f, 1e-30f) > 0.f);
    CHECK_NEAR(dmath::hypot(0.f, 0.f), 0.f, 0.f);
    CHECK_NEAR(dmath::hypot(-0.f, -0.f), 0.f, 0.f);
}

void testBitStableRepeats() {
    for (float v = -10.f; v <= 10.f; v += 0.137f) {
        CHECK(dmath::bitsOf(dmath::sin(v)) == dmath::bitsOf(dmath::sin(v)));
        CHECK(dmath::bitsOf(dmath::exp(v)) == dmath::bitsOf(dmath::exp(v)));
        CHECK(dmath::bitsOf(dmath::log(v > 0.f ? v : 0.5f))
              == dmath::bitsOf(dmath::log(v > 0.f ? v : 0.5f)));
        CHECK(dmath::bitsOf(dmath::atan(v)) == dmath::bitsOf(dmath::atan(v)));
        CHECK(dmath::bitsOf(dmath::hypot(v, 0.5f)) == dmath::bitsOf(dmath::hypot(v, 0.5f)));
        CHECK(dmath::bitsOf(dmath::cosh(v)) == dmath::bitsOf(dmath::cosh(v)));
    }
}

} // namespace

void runMathDeterministicTests() {
    testReferenceValues();
    testAccuracyVsLibm();
    testAtan2Quadrants();
    testEdgeCases();
    testSymmetriesAndMonotonicity();
    testHypotRange();
    testBitStableRepeats();
}
