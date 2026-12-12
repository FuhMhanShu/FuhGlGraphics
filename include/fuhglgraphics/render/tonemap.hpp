#pragma once

/// @file tonemap.hpp
/// @brief G23 tonemapping operators — `render::TonemapOperator` (ACES / Reinhard / Uncharted2 /
/// linear) selected per frame in the G3 tonemap pass (`uOperator` in kTonemapFrag), plus pure
/// CPU twins of each operator for the linear HDR value (before gamma). Unit-testable.
/// The bloom threshold of G17 (`bloomThreshold`) is adjustable the same way.

#include <fuhgl/math/vec.hpp>

#include <cmath>
#include <string>

namespace fuhglgraphics::render {

/// @brief Tonemapping operators of the final pass (applied to `hdr * exposure`, then gamma).
enum class TonemapOperator {
    Aces = 0,      ///< ACES filmic fit (Narkowicz approximation) — the G3 default
    Reinhard = 1,  ///< x / (1 + x) — simple, rolls off to 1
    Uncharted2 = 2, ///< Hable "Uncharted 2" filmic with white point 11.2 — punchy highlights
    Linear = 3,    ///< plain clamp — for debugging/comparison
    Agx = 4,       ///< AgX (Sobotka, Wrensch fit): natural hue-stable rolloff of bright saturated light
};

constexpr int kTonemapOperatorCount = 5;

/// @brief Human-readable name (logs, config, scene serialization).
inline const char* tonemapOperatorName(TonemapOperator op) {
    switch (op) {
        case TonemapOperator::Aces: return "aces";
        case TonemapOperator::Reinhard: return "reinhard";
        case TonemapOperator::Uncharted2: return "uncharted2";
        case TonemapOperator::Linear: return "linear";
        case TonemapOperator::Agx: return "agx";
    }
    return "unknown";
}

/// @brief Inverse of tonemapOperatorName(). False when unknown.
inline bool tonemapOperatorFromName(const std::string& name, TonemapOperator& out) {
    for (int i = 0; i < kTonemapOperatorCount; ++i) {
        const TonemapOperator op = static_cast<TonemapOperator>(i);
        if (name == tonemapOperatorName(op)) {
            out = op;
            return true;
        }
    }
    return false;
}

/// @brief ACES filmic approximation (Narkowicz), per channel, clamped to [0, 1].
inline float tonemapAces(float x) {
    if (x <= 0.f) return 0.f;
    const float c = (x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f);
    return c < 0.f ? 0.f : (c > 1.f ? 1.f : c);
}

/// @brief Reinhard: x / (1 + x), in [0, 1) for x >= 0.
inline float tonemapReinhard(float x) {
    return x <= 0.f ? 0.f : x / (1.f + x);
}

/// @brief Uncharted 2 (Hable) filmic curve with white point W = 11.2, per channel, [0, 1].
inline float tonemapUncharted2(float x) {
    constexpr float A = 0.15f, B = 0.50f, C = 0.10f, D = 0.20f, E = 0.02f, F = 0.30f, W = 11.2f;
    if (x <= 0.f) return 0.f;
    const float cur = ((x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F)) - E / F;
    const float white = ((W * (A * W + C * B) + D * E) / (W * (A * W + B) + D * F)) - E / F;
    const float r = cur / white;
    return r < 0.f ? 0.f : (r > 1.f ? 1.f : r);
}

/// @brief Linear operator: plain clamp.
inline float tonemapLinear(float x) {
    return x < 0.f ? 0.f : (x > 1.f ? 1.f : x);
}

/// @brief AgX contrast curve: 6th-order polynomial fit of the AgX "default contrast" sigmoid on
/// the log-encoded [0, 1] domain (Wrensch). GLSL twin: agxContrast() in tonemap.frag.
inline float agxContrast(float x) {
    const float x2 = x * x, x4 = x2 * x2;
    return 15.5f * x4 * x2 - 40.14f * x4 * x + 31.96f * x4 - 6.868f * x2 * x + 0.4298f * x2 + 0.1191f * x - 0.00232f;
}

/// @brief AgX on a linear RGB color (after exposure, before gamma), result linear in [0, 1].
/// Inset matrix -> log2 encode in [-12.47, 4.03] EV -> contrast sigmoid -> outset matrix ->
/// back to linear (the shader applies the common 1/2.2 encode afterwards). Not per-channel:
/// the inset mixes the channels, which keeps bright saturated lights (fire, sunsets) from
/// skewing to pure primaries. GLSL twin: agx() in tonemap.frag (same column-major matrices).
inline fuhgl::math::Vec3 tonemapAgx(fuhgl::math::Vec3 c) {
    constexpr float kMinEv = -12.47393f, kMaxEv = 4.026069f;
    auto clamp01 = [](float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); };
    auto enc = [&](float v) {
        const float l = v > 0.f ? std::log2(v) : kMinEv;
        const float e = (l < kMinEv ? kMinEv : (l > kMaxEv ? kMaxEv : l));
        return agxContrast((e - kMinEv) / (kMaxEv - kMinEv));
    };
    const float r = 0.842479062253094f * c.x + 0.0784335999999992f * c.y + 0.0792237451477643f * c.z;
    const float g = 0.0423282422610123f * c.x + 0.878468636469772f * c.y + 0.0791661274605434f * c.z;
    const float b = 0.0423756549057051f * c.x + 0.0784336f * c.y + 0.879142973793104f * c.z;
    const float er = enc(r), eg = enc(g), eb = enc(b);
    const float orr = 1.19687900512017f * er - 0.0980208811401368f * eg - 0.0990297440797205f * eb;
    const float og = -0.0528968517574562f * er + 1.15190312990417f * eg - 0.0989611768448433f * eb;
    const float ob = -0.0529716355144438f * er - 0.0980434501171241f * eg + 1.15107367264116f * eb;
    auto lin = [&](float v) { return clamp01(std::pow(v > 0.f ? v : 0.f, 2.2f)); };
    return {lin(orr), lin(og), lin(ob)};
}

/// @brief Applies `op` to one linear HDR channel (after exposure, before gamma). AgX is not
/// per-channel; here it maps the gray value (x, x, x).
inline float tonemapApply(TonemapOperator op, float x) {
    switch (op) {
        case TonemapOperator::Aces: return tonemapAces(x);
        case TonemapOperator::Reinhard: return tonemapReinhard(x);
        case TonemapOperator::Uncharted2: return tonemapUncharted2(x);
        case TonemapOperator::Linear: return tonemapLinear(x);
        case TonemapOperator::Agx: return x <= 0.f ? 0.f : tonemapAgx({x, x, x}).x;
    }
    return tonemapAces(x);
}

/// @brief Applies `op` to an RGB color (after exposure, before gamma).
inline fuhgl::math::Vec3 tonemapApply(TonemapOperator op, fuhgl::math::Vec3 c) {
    if (op == TonemapOperator::Agx) return tonemapAgx(c);
    return {tonemapApply(op, c.x), tonemapApply(op, c.y), tonemapApply(op, c.z)};
}

} // namespace fuhglgraphics::render
