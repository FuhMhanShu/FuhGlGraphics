#pragma once

/// @file deterministic.hpp
/// @brief P3 — deterministic math layer: bit-identical transcendentals across libm
/// builds and CPU types (pure CPU, no GL). The world generators must produce the *same*
/// worlds on every machine (the docs' "Determinismus" rule: same seed + same parameters
/// + same world version = same world), but the C library's sin/cos/exp/log/... differ in
/// the last bits across libm builds — glibc even dispatches CPU-specific implementations
/// at run time (see docs/developer/architecture.md §10). This header provides the deterministic
/// replacements; the generation/simulation call sites route their transcendental calls
/// through `dmath::` instead of `std::`.
///
/// Design (every function: argument reduction to a small interval, then a fixed-order
/// Horner polynomial in IEEE float, then an exact reconstruction):
/// - no libm transcendental contributes to the *result bits*; only IEEE-exact operations
///   are used (`fmod`, `frexp`, `ldexp`, `floor`, `fabs`, comparisons) plus `sqrt`,
///   which IEEE 754 defines as correctly rounded and is therefore bit-identical
///   everywhere;
/// - the polynomials are Taylor forms over the reduced range with exact float
///   constants; the *instruction order* is fixed by the code, so the same binary gives
///   the same bits on any IEEE-conformant CPU. Cross-compiler bit-identity additionally
///   requires `-ffp-contract=off` (FMA contraction of the Horner multiply-adds would
///   change bits per compiler — recommended flag for the deterministic sources);
/// - float precision throughout (the noise/generator code uses float; render targets
///   are 8-bit anyway);
/// - accuracy (abs for trig on the reduced range, rel otherwise): sin/cos ~2e-7,
///   tan ~4e-7 away from the poles, atan/asin/acos ~2e-7, exp ~1e-7, log ~1e-7,
///   pow a few 1e-6 (integer arguments are accurate, not exact);
/// - the GLSL side mirrors these formulas where shaders must agree with the CPU bake.

#include <cmath>
#include <cstdint>
#include <cstring>

// The Horner chains below must not be contracted into fused multiply-adds: FMA keeps a
// single rounding, so it yields different bits per compiler/architecture. GCC/Clang get
// -ffp-contract=off from CMake (see CMakeLists.txt); MSVC honours this pragma, which is
// why every TU that includes this header is contraction-free there as well.
#if defined(_MSC_VER)
#pragma fp_contract(off)
#endif

namespace fuhglgraphics::math {
namespace dmath {

// --- constants (exact float decimal literals, identical on every platform) ----------------

constexpr float kTwoPi = 6.283185307179586476925286766559f;
constexpr float kPi = 3.141592653589793238462643383279f;
constexpr float kHalfPi = 1.570796326794896619231321691640f;
constexpr float kLn2 = 0.693147180559945309417232121458f;
constexpr float kLog2E = 1.442695040888963407359924681002f; ///< 1/ln(2)
constexpr float kInvSqrt2 = 0.707106781186547524400844362105f;

// --- IEEE-754 bit helpers -----------------------------------------------------------------

/// @brief The float's bits as an integer (used by the world hash and the tests).
inline std::uint32_t bitsOf(float v) {
    std::uint32_t u = 0;
    static_assert(sizeof(float) == sizeof(std::uint32_t), "float must be 32-bit");
    std::memcpy(&u, &v, sizeof(u));
    return u;
}
/// @brief The inverse of bitsOf().
inline float fromBits(std::uint32_t u) {
    float v = 0.f;
    std::memcpy(&v, &u, sizeof(v));
    return v;
}

// --- internals: polynomials on the reduced ranges ------------------------------------------

/// @brief Odd Taylor form of sin on [0, pi/2] through x^13: x*(1 + x^2*(c3 + ...)).
/// Truncation error < 1.1e-9 abs; fixed Horner order in x^2.
inline float sinPoly(float x) {
    const float x2 = x * x;
    float p = 1.6059043836821613e-10f;             // +1/13!
    p = p * x2 - 2.5052108385441718e-8f;           // -1/11!
    p = p * x2 + 2.7557319223985893e-6f;           // +1/9!
    p = p * x2 - 1.9841269841269841e-4f;           // -1/5040 (1/7!)
    p = p * x2 + 8.3333333333333333e-3f;           // +1/120 (1/5!)
    p = p * x2 - 1.6666666666666667e-1f;           // -1/6 (1/3!)
    return x * (1.f + x2 * p);
}

/// @brief Even Taylor form of cos on [0, pi/2] through x^12. Truncation error < 6e-9 abs.
inline float cosPoly(float x) {
    const float x2 = x * x;
    float p = 2.0876756987868102e-9f;              // +1/12!
    p = p * x2 - 2.7557319223985893e-7f;           // -1/10!
    p = p * x2 + 2.4801587301587302e-5f;           // +1/40320 (1/8!)
    p = p * x2 - 1.3888888888888889e-3f;           // -1/720 (1/6!)
    p = p * x2 + 4.1666666666666667e-2f;           // +1/24 (1/4!)
    p = p * x2 - 0.5f;                             // -1/2 (1/2!)
    return 1.f + x2 * p;
}

/// @brief Odd Taylor form of atan on [0, 0.199] (after the double halving reduction):
/// u - u^3/3 + u^5/5 - u^7/7. Truncation error < 6e-8 abs.
inline float atanPoly(float u) {
    const float u2 = u * u;
    return u * (1.f + u2 * (-1.f / 3.f + u2 * (1.f / 5.f - u2 * (1.f / 7.f))));
}

/// @brief Radians -> [-pi, pi] (periodicity reduction; std::fmod is IEEE-exact).
inline float wrapPi(float x) {
    float r = std::fmod(x, kTwoPi);
    if (r > kPi) r -= kTwoPi;
    if (r < -kPi) r += kTwoPi;
    return r;
}

// --- trigonometry -------------------------------------------------------------------------

/// @brief Deterministic sin: periodicity reduction to [-pi, pi], symmetry to [0, pi/2],
/// then sinPoly. Max error ~2e-7 abs.
inline float sin(float x) {
    const float r = wrapPi(x);                 // [-pi, pi]
    const bool negative = r < 0.f;
    const float a = negative ? -r : r;         // [0, pi]
    const bool mirror = a > kHalfPi;
    const float red = mirror ? (kPi - a) : a;  // [0, pi/2]
    const float value = sinPoly(red);
    return negative ? -value : value;
}

/// @brief Deterministic cos: symmetry to [0, pi/2], then cosPoly. Max error ~2e-7 abs.
inline float cos(float x) {
    const float r = wrapPi(x);                 // [-pi, pi]
    const float a = r < 0.f ? -r : r;          // [0, pi]
    const bool mirror = a > kHalfPi;
    const float red = mirror ? (kPi - a) : a;  // [0, pi/2]
    const float value = cosPoly(red);
    return mirror ? -value : value;
}

/// @brief Deterministic tan: reduction mod pi onto [-pi/2, pi/2]; away from the pole
/// sin/cos, near the pole the well-conditioned identity tan(a) = cot(pi/2 - a) (the
/// naive sin/cos would lose the relative accuracy of libm there, since cos(a) -> 0
/// while the polynomial error stays absolute). The poles return +/-inf like the C
/// library (libm's tanf(pi/2) returns a huge finite value because float pi/2 < real
/// pi/2 — a deviation only exactly at the pole, documented). Max error ~2e-7 relative.
inline float tan(float x) {
    const float r0 = std::fmod(x, kPi);        // exact IEEE remainder, (-pi, pi) — no
    const bool negative = r0 < 0.f;            // pre-addition rounding near the pole
    const float a = negative ? -r0 : r0;       // [0, pi) exact
    if (a <= kHalfPi * 0.5f) {
        const float value = sinPoly(a) / cosPoly(a); // well-conditioned here
        return negative ? -value : value;
    }
    // e = pi/2 - a in double: the float kHalfPi is biased by +4.4e-8 against true pi/2,
    // and cot(e) ~ 1/e would amplify that to a 3.5e-6 relative error at e ~ 0.012
    // (IEEE double arithmetic is exactly rounded, hence platform-independent).
    const float e = static_cast<float>(1.570796326794896619231321691640 - static_cast<double>(a));
    const float value = cosPoly(e) / sinPoly(e); // tan(a) = cos(pi/2-a)/sin(pi/2-a) for all a
    return negative ? -value : value;
}

/// @brief Deterministic atan: odd symmetry + the reciprocal identity for |x| > 1, then
/// the double halving x -> x/(1+sqrt(1+x^2)) (twice) onto [0, 0.199] and atanPoly.
/// Max error ~2e-7 abs.
inline float atan(float x) {
    const float ax = x < 0.f ? -x : x;
    if (ax < 1e-8f) return x;                              // linear range
    if (ax > 1.f) {                                        // reciprocal identity
        const float a = kHalfPi - atan(1.f / ax);
        return x < 0.f ? -a : a;
    }
    float u = ax / (1.f + std::sqrt(1.f + ax * ax));       // atan(x) = 2*atan(u)
    u = u / (1.f + std::sqrt(1.f + u * u));                //            = 4*atan(v)
    const float value = 4.f * atanPoly(u);
    return x < 0.f ? -value : value;
}

/// @brief Deterministic asin = atan(x/sqrt(1-x^2)); +/-pi/2 at +/-1, NaN outside [-1, 1].
inline float asin(float x) {
    if (x != x) return x;                                  // NaN passthrough
    if (x > 1.f || x < -1.f) return std::nanf("");
    if (x == 1.f) return kHalfPi;
    if (x == -1.f) return -kHalfPi;
    return atan(x / std::sqrt(1.f - x * x));
}

/// @brief Deterministic acos = pi/2 - asin(x).
inline float acos(float x) { return kHalfPi - asin(x); }

/// @brief Deterministic atan2 over all quadrants (atan2(0, 0) = 0 by convention;
/// y = -0 with x < 0 returns +pi like the C library does for y = +0).
inline float atan2(float y, float x) {
    if (x == 0.f && y == 0.f) return 0.f;
    if (x == 0.f) return y > 0.f ? kHalfPi : -kHalfPi;
    const float q = atan(y / x);                           // [-pi/2, pi/2]
    if (x > 0.f) return q;
    return y >= 0.f ? q + kPi : q - kPi;
}

// --- exponential / logarithm / power ------------------------------------------------------

/// @brief Deterministic exp: round-to-nearest reduction onto r in [-ln2/2, ln2/2], the
/// degree-7 Taylor polynomial, exact scaling via std::ldexp. Max error ~1e-7 relative.
inline float exp(float x) {
    if (x > 88.72f) return INFINITY;                       // exp overflow limit (float)
    if (x < -103.97f) return 0.f;                          // underflow (no denormal range)
    const int k = static_cast<int>(std::floor(x * kLog2E + 0.5f));
    const float r = x - static_cast<float>(k) * kLn2;      // [-ln2/2, ln2/2]
    float p = 1.f / 5040.f;
    p = p * r + 1.f / 720.f;
    p = p * r + 1.f / 120.f;
    p = p * r + 1.f / 24.f;
    p = p * r + 1.f / 6.f;
    p = p * r + 0.5f;
    p = p * r + 1.f;
    return std::ldexp(p * r + 1.f, k);                     // 2^k * (1 + r + r^2/2 + ...)
}

/// @brief Deterministic log: exponent reduction via std::frexp (exact) onto m in
/// [1/sqrt(2), sqrt(2)), then the atanh form log(m) = 2*atanh((m-1)/(m+1)) with the
/// degree-9 odd polynomial. Max error ~1e-7 relative. log(0) = -inf, log(< 0) = NaN.
inline float log(float x) {
    if (x != x) return x;                                  // NaN passthrough
    if (x > 3.402823466e38f) return x;                     // +inf
    if (x < 0.f) return std::nanf("");
    if (x == 0.f) return -INFINITY;
    int k = 0;
    float m = std::frexp(x, &k);                           // x = m * 2^k, m in [0.5, 1)
    if (m < kInvSqrt2) { m *= 2.f; --k; }                  // m in [1/sqrt2, sqrt2)
    const float s = (m - 1.f) / (m + 1.f);                 // |s| <= 0.1716
    const float s2 = s * s;
    float sum = 1.f / 9.f;
    sum = sum * s2 + 1.f / 7.f;
    sum = sum * s2 + 1.f / 5.f;
    sum = sum * s2 + 1.f / 3.f;
    return 2.f * s * (1.f + s2 * sum) + static_cast<float>(k) * kLn2;
}

/// @brief Deterministic pow(x, y) = exp(y*log(x)) for x > 0 (the generators only use
/// positive bases). x = 0: 1 for y = 0, 0 for y > 0, +inf for y < 0; x < 0: NaN (no
/// complex branch). Integer results are accurate to a few 1e-6 relative, not exact.
inline float pow(float x, float y) {
    if (y == 0.f) return 1.f;
    if (x == 0.f) return y > 0.f ? 0.f : INFINITY;
    if (x < 0.f || x != x || y != y) return std::nanf("");
    return exp(y * log(x));
}

/// @brief Deterministic cosh = (exp(x) + exp(-x)) / 2 on top of dmath::exp (no libm
/// cosh). Max error ~2e-7 relative for |x| <= 20 (the catenary spans of the bridge
/// generator); beyond that exp(20) amplifies the exp error, which stays ~1e-6.
inline float cosh(float x) {
    const float e = exp(x < 0.f ? -x : x);
    if (e > 1e18f) return e * 0.5f; // exp(|x|) alone overflows past |x| ~ 88: drop exp(-|x|)
    return 0.5f * (e + 1.f / e);
}

/// @brief Deterministic hypot = sqrt(x^2 + y^2) without the libm (whose last bits differ
/// per implementation). The larger magnitude is factored out, so the intermediate does
/// not overflow/underflow (|x| ~ 1e38 stays finite); IEEE-exact mul/add/div plus the
/// correctly rounded sqrt. Max error ~1e-7 relative — enough for the distance tests in
/// the generators/scatter code, where only the *bits* must be reproducible.
inline float hypot(float x, float y) {
    const float ax = x < 0.f ? -x : x;
    const float ay = y < 0.f ? -y : y;
    const float hi = ax > ay ? ax : ay;
    const float lo = ax > ay ? ay : ax;
    if (hi == 0.f) return 0.f;
    const float ratio = lo / hi;            // [0, 1] -> scaling keeps everything in range
    return hi * std::sqrt(1.f + ratio * ratio);
}

/// @brief sqrt: std::sqrt is IEEE 754 correctly rounded and hence already bit-identical
/// on every conformant platform — provided so the call sites route ALL transcendentals
/// through `dmath::` uniformly.
inline float sqrt(float x) { return std::sqrt(x); }

} // namespace dmath
} // namespace fuhglgraphics::math
