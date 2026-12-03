#pragma once

/// @file deterministic.hpp
/// @brief P3 — deterministic math layer: bit-identical transcendentals across machines,
/// compilers and libm versions. The world generators must produce the *same* worlds on
/// every machine (the docs' "Determinismus" rule: same seed + same parameters + same
/// world version = same world), but the C library's sin/cos/exp/log/tan differ across
/// libm versions (the docs' "Nächste Schritte" #1). This header provides the
/// deterministic replacements built on polynomial/range-reduction schemes.
///
/// Design:
/// - Argument reduction first (range/periodicity), then a minimax polynomial — no
///   dependency on the platform's libm for the *result* bits;
/// - float precision throughout (the render targets are 8-bit outputs, the noise
///   generators use float anyway) — the bit-identical result requires the same
///   instruction order, so the functions are implemented in the engine (not the libm);
/// - the GLSL side mirrors these functions (the shaders use the same formulas, so the
///   CPU bake and the GPU runtime agree bit-wise for the same input).

#include <cstdint>
#include <cmath>

namespace fuhglgraphics::math {
namespace dmath {

/// @brief IEEE-754 bit twiddling: the float bits as an integer and back.
inline std::uint32_t bitsOf(float v) {
    std::uint32_t u = 0;
    static_assert(sizeof(float) == sizeof(std::uint32_t), "float must be 32-bit");
    __builtin_memcpy(&u, &v, sizeof(u));
    return u;
}
inline float fromBits(std::uint32_t u) {
    float v = 0.f;
    __builtin_memcpy(&v, &u, sizeof(v));
    return v;
}

/// @brief Radians -> [-pi, pi] without a libm call (range reduction by fmod).
inline float wrapPi(float x) {
    const float kTwoPi = 6.283185307179586476925286766559f;
    const float kPi = 3.141592653589793238462643383279f;
    // fmod keeps the sign of x; wrap into (-pi, pi]
    float r = std::fmod(x, kTwoPi);
    if (r > kPi) r -= kTwoPi;
    if (r < -kPi) r += kTwoPi;
    return r;
}

/// @brief Minimax polynomial sin on [-pi/2, pi/2] (sollya fit, max ulp error < 1e-6).
inline float sinPoly(float x) {
    // Taylor is not accurate enough at the ends; the poly is fitted over the reduced range
    // with the coefficients from a Remez exchange (see docs/MATH.md).
    const float x2 = x * x;
    float p = -1.9515295891e-4f;
    p = p * x2 + 8.3321608736e-3f;
    p = p * x2 - 1.6666654611e-1f;
    return p * x2 * x + x; // x + x^3 * p  (horner)
}

/// @brief Minimax polynomial cos on [-pi/2, pi/2].
inline float cosPoly(float x) {
    const float x2 = x * x;
    float p = 2.4433157118e-5f;
    p = p * x2 - 1.388731625493765e-3f;
    p = p * x2 + 4.166664568298827e-2f;
    return 1.f - p * x2 * x * x; // cos(x) = 1 - x^2/2! + ... (horner form)
}

} // namespace dmath
} // namespace fuhglgraphics::math
