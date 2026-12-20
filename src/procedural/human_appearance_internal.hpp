#pragma once

// Shared head-local appearance parameters. Geometry and paint must use the same
// identity and hairline; otherwise lips and scalp colors drift from their shapes.
#include "creature_internal.hpp"
#include <fuhglgraphics/procedural/humangen.hpp>

namespace fuhglgraphics::procedural::detail {

struct MouthProfile {
    float halfWidth; ///< in head heights
    float fullness;  ///< common scale for lip geometry and vermilion
};

inline MouthProfile mouthProfile(const HumanBlueprint& bp) {
    const float growth = fuhgl::math::smoothstep(0.f, 12.f, bp.age);
    const bool male = bp.sex == Sex::Male;
    return {
        lerpF(0.09f, 0.112f, growth) * (male ? 1.f : 0.97f) *
            lerpF(0.86f, 1.14f, hash01(bp.seed, 105u)) * (1.f + 0.18f * bp.face.mouthWidth),
        lerpF(0.8f, 1.f, growth) * (male ? 1.f - 0.08f * bp.puberty : 1.12f + 0.08f * bp.puberty) *
            lerpF(0.82f, 1.12f, hash01(bp.seed, 106u)) * (1.f - 0.15f * bp.elderly) * (1.f + 0.35f * bp.face.lipFullness)
    };
}

/// Signed distance-like scalp mask in head heights (positive inside). The
/// rounded hairline follows the forehead, temple recession and nape. Both
/// strand sampling and scalp coloration use this exact boundary.
inline float scalpMargin(const HumanBlueprint& bp, const Vec3& q) {
    if (bp.hair == HairStyle::Bald)
        return std::fmin(std::fmin(q.y + 0.24f, 0.04f - q.y), 0.02f - q.z);
    const float front = fuhgl::math::smoothstep(-0.15f, 0.25f, q.z);
    const float temples = fuhgl::math::smoothstep(0.08f, 0.24f, std::fabs(q.x));
    const float recession = (bp.sex == Sex::Male ? 0.05f + 0.06f * bp.elderly : 0.015f) *
                            bp.puberty * temples * front;
    const float centerPeak = 0.018f * (1.f - temples) * front * hash01(bp.seed, 107u);
    const float nape = bp.hair == HairStyle::Long ? -0.42f : -0.24f;
    const float line = lerpF(nape, 0.25f, front) + recession - centerPeak;
    // Keep roots away from the pinna even when the head has prominent ears.
    const float earClearance = std::fmax(0.30f - std::fabs(q.x),
                               std::fmax(q.y - 0.015f, -0.12f - q.z));
    return std::fmin(q.y - line, earClearance);
}

} // namespace fuhglgraphics::procedural::detail
