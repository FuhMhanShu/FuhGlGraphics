#pragma once

/// @file vegetation_wind.hpp
/// @brief P4 vegetation wind (Effect::VegetationWind): vertex bending of plants in the G-buffer
/// pass, with matching motion vectors (TAA / motion blur see the sway).
///
/// Every vertex above its object's origin (the model matrix translation = the plant's base) is
/// pushed along the wind, quadratically with the height above the base for small plants and
/// about linearly for tall ones (`bend * h^2 / (1 + h)`). The push is
///   - the main bend: wind amount x gust; gusts are waves travelling along the wind direction
///     (`gustScale` 1/m, `gustSpeed` 1/s, `gustAmount` share), so a field of grass ripples,
///   - a per-plant sway (phase from the base position) and
///   - a fast per-vertex flutter across the wind (leaves, blade tips).
/// The horizontal push is limited to 85 % of the height and the vertex drops so the stem keeps
/// about its length. The wind amount is `strength * speed / 8` (speed in m/s; from the weather
/// system's windSpeed / windDirection when `followWeather` and a weather system is rendered).
///
/// What sways: InstanceBatch::wind > 0 (per batch, e.g. grass 1.5, trees 0.05) and draw items
/// whose material id has its bit set in `materialMask` (bend `itemBend`).
/// `VegetationWindSettings::pushes` also bends grass and bushes away from figures, with or without wind.
/// `vegetationWindOffset()` is the CPU twin of the shader (deferred/vegetation_wind.glsl).

#include <fuhgl/math.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fuhglgraphics::render {

/// @brief Settings of Effect::VegetationWind (DeferredRenderer::vegetationWind).
struct VegetationWindSettings {
    float strength = 1.f;           ///< multiplier on the wind amount
    float speed = 4.f;              ///< wind speed in m/s without a weather system
    float direction = 0.f;          ///< radians in the XZ plane, direction the wind blows toward (0 = +Z)
    bool followWeather = true;      ///< take speed and direction from the rendered weather system
    float gustScale = 0.035f;       ///< gust waves per metre along the wind
    float gustSpeed = 0.35f;        ///< gust waves per second
    float gustAmount = 0.6f;        ///< share of the bend that comes and goes with the gusts
    float flutter = 0.3f;           ///< fast per-vertex flutter across the wind (share of the bend)
    std::uint32_t materialMask = 0; ///< draw items (not batches) with these material ids sway
    float itemBend = 0.5f;          ///< bend of those items
    /// Figures that bend grass and bushes aside while they walk through: position of the feet and radius. The first
    /// `kMaxVegetationPushes` count. Plants with a bend below `kPushedBend` (trees) stand firm.
    std::vector<fuhgl::math::Vec4> pushes;
};
inline constexpr int kMaxVegetationPushes = 8;
inline constexpr float kPushedBend = 0.2f;

/// @brief Horizontal offset (x, z) of a vertex `h` above the plant's base, pushed away by one figure (CPU twin of the shader).
inline fuhgl::math::Vec2 vegetationPushOffset(fuhgl::math::Vec3 worldPos, float h, fuhgl::math::Vec4 push) {
    const float dx = worldPos.x - push.x, dz = worldPos.z - push.z, away = std::sqrt(dx * dx + dz * dz);
    if (h <= 0.f || away >= push.w || std::fabs(worldPos.y - push.y) >= 4.f) return {0.f, 0.f};
    const float k = (push.w - away) * std::min(h, 1.f) * 0.8f / std::max(away, 0.05f);
    return {dx * k, dz * k};
}

/// @brief Wind amount (unitless bend driver) from speed and strength.
inline float vegetationWindAmount(float speed, float strength) { return std::max(speed, 0.f) * std::max(strength, 0.f) / 8.f; }

/// @brief Unit wind direction in XZ (x, z) from the angle (0 = +Z, like the weather system).
inline fuhgl::math::Vec2 vegetationWindDir(float radians) { return {std::sin(radians), std::cos(radians)}; }

/// @brief CPU twin of windOffset() in deferred/vegetation_wind.glsl: world-space offset of the
/// vertex at `worldPos` of a plant whose base is at `origin`, at time `t` (seconds).
inline fuhgl::math::Vec3 vegetationWindOffset(fuhgl::math::Vec3 worldPos, fuhgl::math::Vec3 origin, float bend,
                                              float amount, fuhgl::math::Vec2 dir, float t,
                                              const VegetationWindSettings& s) {
    const float h = std::max(worldPos.y - origin.y, 0.f);
    if (h <= 0.f || bend <= 0.f || amount <= 0.f) return {0.f, 0.f, 0.f};
    const float twoPi = 6.2831853f;
    const float k = bend * h * h / (1.f + h);
    const float along = origin.x * dir.x + origin.z * dir.y;
    const float gustWave = 0.5f + 0.5f * std::sin(twoPi * (along * s.gustScale - t * s.gustSpeed));
    const float gust = 1.f - s.gustAmount + s.gustAmount * gustWave;
    const float ph = origin.x * 0.1731f + origin.z * 0.2417f;
    const float plantPhase = (ph - std::floor(ph)) * twoPi;
    const float sway = 0.25f * std::sin(t * 1.9f + plantPhase);
    const float main = amount * gust * (1.f + sway);
    const float fl = s.flutter * amount * gust *
                     std::sin(t * 7.3f + plantPhase + 2.3f * worldPos.x + 1.7f * worldPos.y + 3.1f * worldPos.z);
    float ox = (dir.x * main - dir.y * fl) * k;
    float oz = (dir.y * main + dir.x * fl) * k;
    float hor = std::sqrt(ox * ox + oz * oz);
    const float maxHor = 0.85f * h;
    if (hor > maxHor) {
        ox *= maxHor / hor;
        oz *= maxHor / hor;
        hor = maxHor;
    }
    const float oy = -hor * hor / (2.f * std::max(h, 0.05f));
    return {ox, oy, oz};
}

} // namespace fuhglgraphics::render
