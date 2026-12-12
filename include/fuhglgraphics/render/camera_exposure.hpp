#pragma once

/// @file camera_exposure.hpp
/// @brief P1 camera post: eye adaptation (auto exposure), lens vignette and film grain of the
/// tonemap pass. The GPU side: the "exposure" feedback pass (deferred/exposure.frag) meters the
/// HDR frame into a 1x1 target holding the adapted log2 luminance; the tonemap pass turns it
/// into an exposure factor, darkens the corners (vignette, in HDR) and adds grain (display
/// space). This header holds the settings and the pure CPU twins (unit-testable, no GL).

#include <cmath>

namespace fuhglgraphics::render {

/// @brief Eye adaptation settings (on/off: Effect::AutoExposure). Exposure follows the
/// center-weighted average scene luminance; the final exposure is
/// `DeferredRenderer::exposure * weather * autoExposureFactor()`, so `exposure` acts as
/// exposure compensation while the effect is on.
struct AutoExposure {
    float key = 0.18f;          ///< target middle gray the average luminance is mapped to
    float minEv = -4.f;         ///< exposure clamp in EV (log2 of the factor): darkest allowed boost
    float maxEv = 6.f;          ///< brightest allowed boost (night / dark interiors)
    float speedUp = 3.f;        ///< adaptation rate (1/s) toward a brighter scene (eyes close fast)
    float speedDown = 1.f;      ///< adaptation rate (1/s) toward a darker scene (eyes open slowly)
    float deltaTime = -1.f;     ///< seconds per frame; < 0 = measured between render() calls
};

/// @brief Lens/film look strengths (on/off: Effect::Vignette / Effect::FilmGrain).
struct CameraLook {
    float vignette = 0.35f;     ///< corner darkening 0..1 (1 = black corners)
    float grain = 0.03f;        ///< film grain amplitude in display space (0.02..0.06 is subtle)
};

/// @brief Range of the metered log2 luminance (shader clamps samples to it; also the first
/// frame's fallback).
constexpr float kExposureMinLog = -12.f;
constexpr float kExposureMaxLog = 12.f;

/// @brief One adaptation step of the log2 average luminance: exponential approach toward
/// `targetLog` with rate speedUp (brighter target) / speedDown (darker), frame-rate independent.
/// GLSL twin: main() in deferred/exposure.frag.
inline float adaptLogLuminance(float prevLog, float targetLog, float dt, float speedUp, float speedDown) {
    const float rate = targetLog > prevLog ? speedUp : speedDown;
    const float k = 1.f - std::exp(-(dt > 0.f ? dt : 0.f) * (rate > 0.f ? rate : 0.f));
    return prevLog + (targetLog - prevLog) * k;
}

/// @brief Exposure factor for an adapted log2 average luminance: key / avg, clamped to
/// [2^minEv, 2^maxEv]. GLSL twin: autoExposureFactor() in deferred/tonemap.frag.
inline float autoExposureFactor(float avgLog, const AutoExposure& ae) {
    float ev = std::log2(ae.key > 1e-6f ? ae.key : 1e-6f) - avgLog;
    ev = ev < ae.minEv ? ae.minEv : (ev > ae.maxEv ? ae.maxEv : ev);
    return std::exp2(ev);
}

/// @brief Center weight of a metering sample at uv in [0,1]^2 (1 at the center, 0.25 at the
/// corners): the center counts more, like a camera's center-weighted metering.
/// GLSL twin: in deferred/exposure.frag.
inline float meteringWeight(float u, float v) {
    const float dx = (u - 0.5f) * 2.f, dy = (v - 0.5f) * 2.f;
    const float d2 = (dx * dx + dy * dy) * 0.5f; // 0 center .. 1 corner
    return 1.f - 0.75f * d2;
}

/// @brief Vignette factor at uv in [0,1]^2 (aspect-corrected radius, smooth cos^4-like
/// falloff): 1 at the center, 1 - strength at the corners. GLSL twin: in deferred/tonemap.frag.
inline float vignetteFactor(float u, float v, float aspect, float strength) {
    const float dx = (u - 0.5f) * aspect, dy = v - 0.5f;
    const float rCorner2 = 0.25f * aspect * aspect + 0.25f;
    const float r2 = (dx * dx + dy * dy) / rCorner2; // 0 center .. 1 corner
    const float f = 1.f - strength * r2 * r2 * (3.f - 2.f * r2); // smooth, steeper toward the corner
    return f < 0.f ? 0.f : f;
}

} // namespace fuhglgraphics::render
