// PI-4/PI-5 — device class used by the renderer (effect gating) and by the world layer (streaming,
// density). Pure functions, no GL calls: unit-testable without a context.
#pragma once

#include "effects.hpp"

#include <fuhgl/gl/info.hpp>

namespace fuhglgraphics::render {

/// @brief Low = Pi 4/5 class (GL 3.1 / GLES 3.1), Mid = ~2020 PC (GL 3.3 - 4.2),
/// High = GL 4.3+ with compute. Detection gives the *capability* tier; an app or settings menu may
/// pick a lower one (a 2020 PC with GL 4.6 is detected High and may still run Mid).
enum class HardwareTier { Low, Mid, High };

inline const char* hardwareTierName(HardwareTier t) {
    switch (t) {
        case HardwareTier::Low: return "low";
        case HardwareTier::Mid: return "mid";
        case HardwareTier::High: return "high";
    }
    return "?";
}

/// @brief Capability tier from version + feature flags only (the GL loader is desktop GL: a GLES 3.1
/// context reports its version too and lands in Low).
inline HardwareTier detectHardwareTier(const fuhgl::gl::Version& v, const fuhgl::gl::Features& f) {
    if (!v.atLeast(3, 3)) return HardwareTier::Low; // Pi 4 / Mesa V3D: GL 3.1, GLES 3.1
    if (v.atLeast(4, 3) && f.compute) return HardwareTier::High;
    return HardwareTier::Mid;
}

/// @brief Effects the Low tier (LowRenderer) is designed to run: one sun cascade, sky, simple water,
/// CPU particles, tonemap + upscale. Everything else (SSAO/HBAO, SSR, GI, volumetrics, TAA, decals,
/// DoF, bloom chain, probes, ...) is off there. Mid and High allow every effect.
inline bool effectAllowedOnTier(Effect e, HardwareTier tier) {
    if (tier != HardwareTier::Low) return true;
    switch (e) {
        case Effect::Tonemap:
        case Effect::Upscale:
        case Effect::Shadows:
        case Effect::CsmShadows:
        case Effect::Particles:
        case Effect::Water:
        case Effect::Sky:
        case Effect::DebugHud:
        case Effect::OcclusionCulling: // P5: culling saves work, cheap tiers profit most
        case Effect::ShadowCulling:
            return true;
        default:
            return false;
    }
}

/// @brief GL version AND tier: can this device run the effect at this tier? (F39 version gate plus the
/// tier cut-off.) The tier argument is what the app chose to run, not necessarily what was detected.
inline bool effectSupported(Effect e, const fuhgl::gl::DeviceInfo& info, HardwareTier tier) {
    return effectAllowedOnTier(e, tier) && effectSupported(e, info.version.major, info.version.minor);
}

} // namespace fuhglgraphics::render
