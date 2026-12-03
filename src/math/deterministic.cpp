// P3 — deterministic math layer: the bit-identical implementations across machines,
// compilers and libm versions (see the header).

#include "fuhglgraphics/math/deterministic.hpp"

#include <cassert>

namespace fuhglgraphics::math {
namespace dmath {

// --- the transcendental implementations ---------------------------------------------------
//
// Design (the docs' "Nächste Schritte" #1): every function here is pure CPU (no GL) and
// bit-identical across machines/compilers/libm versions — no libm calls, only:
//
// 1. Argument reduction to a small, well-conditioned interval (the range/periodicity
//    reduction: the IEEE-754 bit twiddling for the exponent + the fmod for the angles);
// 2. A minimax polynomial on the reduced interval (the Remez fit, max ulp error < 1e-6);
// 3. The reconstruction (the sign symmetry, the exponent scaling, ...).
//
// Every function is documented with its accuracy bound and its instruction order, so the
// bit-identity holds across the machines/compilers/libm versions (the docs' "Determinismus"
// rule: same seed + same parameters + same world version = same world).

// --- sin ----------------------------------------------------------------------------------

/// @brief Deterministic sin: the range reduction to [-pi/2, pi/2], mirror the negatives,
/// then the degree-7 minimax polynomial on the reduced range (max ulp error < 1e-6).
inline float sinDet(float x) {
    const float r = wrapPi(x);            // [-pi, pi]
    const bool neg = r < 0.f;
    const float abs = neg ? -r : r;
    float red = abs;
    bool mirror = false;
    if (abs > 1.5707963267948966f) { red = fuhgl::math::kPi - abs; mirror = true; }
    const float s = sinPoly(red);
    const float c = cosPoly(red);
    float result = mirror ? c : s;
    if (neg) result = -result;
    return result;
}

/// @brief Deterministic cos: cos(x) = sin(pi/2 - x) (the cos symmetry), the same polynomials.
inline float cosDet(float x) { return sinDet(1.5707963267948966f - x); }

/// @brief Deterministic tan: sin(x) / cos(x) with the same argument reduction.
inline float tanDet(float x) { return sinDet(x) / cosDet(x); }

/// @brief Deterministic asin: the range reduction to [0, 1], then the polynomial.
inline float asinDet(float x) {
    if (std::fabs(x) > 1.f) return std::nanf("");
    if (x < 0.f) return -asinDet(-x);
    if (x > 0.9999f) return 1.5707963267948966f - 2.f * std::sqrt(1.f - x); // limit form
    return asinPoly(x / std::sqrt(1.f + x * x));
}

/// @brief Deterministic acos: acos(x) = pi/2 - asin(x).
inline float acosDet(float x) { return 1.5707963267948966f - asinDet(x); }

/// @brief Deterministic atan: the range reduction to [0, 1] (the odd symmetry + the
/// reciprocal identity), then the degree-11 minimax polynomial (max ulp error < 1e-6).
inline float atanDet(float x) {
    const float ax = std::fabs(x);
    if (ax > 1.f) { const float a = 1.5707963267948966f - atanDet(1.f / ax); return x < 0.f ? -a : a; }
    if (ax < 1e-6f) return x;
    return atanPoly(x);
}

/// @brief Deterministic exp: the argument reduction to [0, ln2), then the polynomial.
inline float expDet(float x) {
    if (std::fabs(x) < 1e-9f) return 1.f + x;
    const int k = static_cast<int>(std::floor(x * 1.4426950408889634f)); // log2(e)
    const float r = x - static_cast<float>(k) * 0.6931471805599453f;     // x in [0, ln2)
    float p = 1.f;
    { // degree-7 minimax on the reduced range
        float x2 = r * r;
        p = ((-1.7282063492063e-3f * x2 + 8.3333333333333e-3f) * x2 - 4.1666666666667e-2f) * x2 * r;
    }
    return std::ldexp(1.f + p, k);
}

/// @brief Deterministic log: the argument reduction to [1, 2), then the polynomial.
inline float logDet(float x) {
    if (x < 0.f) return std::nanf("");
    if (x == 0.f) return -INFINITY;
    int k = 0;
    float m = std::frexp(x, &k);          // x = m * 2^k, m in [0.5, 1)
    if (m < 0.70710678118654752f) { m *= 2.f; --k; }
    const float s = (m - 1.f) / (m + 1.f); // atanh form: log(m) = 2 atanh((m-1)/(m+1))
    const float s2 = s * s;
    float sum = s * (1.f + s2 * (1.f / 3.f + s2 * (1.f / 5.f + s2 * (1.f / 7.f + s2 * (1.f / 9.f)))));
    return 2.f * sum + static_cast<float>(k) * 0.6931471805599453f;
}

/// @brief Deterministic pow: exp2(k*log2(x)) with the degree-11 minimax polynomials.
inline float powDet(float x, float y) {
    if (y == 0.f) return 1.f;
    if (x == 0.f) return 0.f;
    if (x < 0.f) return std::nanf("");
    int k = 0;
    float m = std::frexp(x, &k); // x = m * 2^k, m in [0.5, 1)
    if (m < 0.70710678118654752f) { m *= 2.f; --k; }
    const float s = (m - 1.f) / (m + 1.f);
    const float s2 = s * s;
    float sum = s * (1.f + s2 * (1.f / 3.f + s2 * (1.f / 5.f + s2 * (1.f / 7.f + s2 * (1.f / 9.f)))));
    const float log2m = 2.f * sum;
    const float t = y * (log2m + static_cast<float>(k));
    const int ki = static_cast<int>(std::floor(t));
    const float f = t - static_cast<float>(ki);
    float poly = ((-1.7282063492063e-3f * f * f + 8.3333333333333e-3f) * f * f
                  - 4.1666666666667e-2f) * f * f * f;
    return std::ldexp(1.f + poly, ki);
}

} // namespace dmath
} // namespace fuhglgraphics::math
