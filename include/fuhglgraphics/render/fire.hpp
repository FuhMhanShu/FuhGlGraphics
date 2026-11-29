#pragma once

/// @file fire.hpp
/// @brief G43 physically based fire + heat haze for the G3 deferred renderer.
///
/// - `blackbodyRgb(T)`: Planck spectrum integrated against the CIE 1931 color-matching
///   functions (multi-lobe Gaussian fit, Wyman et al. 2013) -> XYZ -> linear sRGB,
///   normalized to luminance 1; `blackbodyLuminance(T)` gives the relative radiance, so a
///   1800 K flame core is ~6x brighter than its 1200 K tips (Stefan-Boltzmann within the
///   visible band). Glowing embers, the flame and the fire light all take their color from it.
/// - `render::FireSource`: one fire. Effect::Fire raymarches a volumetric flame (temperature
///   field from buoyant, upward-advected turbulence; emission = blackbody(T) * soot density,
///   cooler soot above absorbs) against the G-buffer depth.
/// - Effect::HeatHaze: the hot plume above every fire changes the refractive index of air
///   (Gladstone-Dale: n - 1 = 2.93e-4 * T0 / T); the pass integrates the gradient of n
///   perpendicular to each camera ray through the turbulent plume (Morton-Taylor-Turner:
///   centerline excess temperature ~ z^-5/3, plume radius ~ 6/5 alpha z) and displaces the
///   background by the resulting deflection angle — physically scaled, `hazeStrength = 1`.
/// - `fireLight()`: flickering point light with the blackbody color of the flame.
///
/// Every function here is pure (no GL) and mirrors the GLSL of the passes, so it is
/// unit-testable headless.

#include <fuhgl/math.hpp>
#include <fuhgl/render/light.hpp>

namespace fuhglgraphics::render {

/// @brief Ambient air temperature in Kelvin used as the default plume background.
inline constexpr float kAmbientKelvin = 293.f;

/// @brief Blackbody color at temperature `kelvin` in linear sRGB, normalized to luminance
/// (Y) = 1. Channels may exceed 1 for very hot/cold temperatures (no clamping); negative
/// sRGB components (outside the gamut, < 1000 K) are clamped to 0.
fuhgl::math::Vec3 blackbodyRgb(float kelvin);

/// @brief Relative visible radiance (CIE Y of the Planck spectrum) at `kelvin`, normalized
/// to 1 at `referenceKelvin`.
float blackbodyLuminance(float kelvin, float referenceKelvin = 1500.f);

/// @brief Refractive index of air at temperature `kelvin` and normal pressure
/// (Gladstone-Dale, ideal gas): n = 1 + 2.93e-4 * 288.15 / T.
float airRefractiveIndex(float kelvin);

/// @brief One fire (flame volume + hot plume). Positions in world space.
struct FireSource {
    fuhgl::math::Vec3 position{0.f, 0.f, 0.f}; ///< base center of the flames (on the fuel)
    float radius = 0.35f;          ///< base radius of the fuel bed / flame, m
    float height = 1.1f;           ///< visible flame height, m
    float temperature = 1500.f;    ///< peak flame temperature, K (wood fire ~1300..1600 K)
    float ambient = kAmbientKelvin; ///< surrounding air temperature, K
    float intensity = 1.f;         ///< emission scale (HDR)
    float turbulence = 1.f;        ///< flicker / tongue strength 0..2
    float soot = 0.35f;            ///< absorption of the cooled soot above the flame 0..1
    float plumeHeight = 3.f;       ///< height of the hot plume that drives the heat haze, m
    float hazeStrength = 1.f;      ///< heat-haze scale (1 = physical deflection)
    float eddyScale = 0.07f;       ///< size of the turbulent eddies in the plume, m
    float time = 0.f;              ///< animation time in s (advance per frame)
    unsigned seed = 1u;            ///< noise offset (several fires flicker differently)
    bool visible = true;           ///< false: invisible heat source (exhaust, hot stone) — haze only
};

/// @brief Plume centerline excess temperature (K above ambient) at height `z` above the
/// flame tip region: constant inside the flame, then the Morton-Taylor-Turner z^-5/3 decay.
float plumeExcessTemperature(const FireSource& f, float z);

/// @brief Plume radius (Gaussian e-fold width) at height `z` above the fire base.
float plumeRadius(const FireSource& f, float z);

/// @brief Mean (time-averaged, turbulence-free) temperature in K at world point `p`.
float fireTemperatureAt(const FireSource& f, const fuhgl::math::Vec3& p);

/// @brief CPU twin of the heat-haze pass for one ray: integrates the gradient of the
/// refractive index perpendicular to the ray direction `dir` from `origin` over
/// [0, maxDist] through the mean plume (no turbulence) and returns the deflection angle
/// vector (world space, radians). Its magnitude is the physical bending of the light.
fuhgl::math::Vec3 heatHazeDeflection(const FireSource& f, const fuhgl::math::Vec3& origin,
                                     const fuhgl::math::Vec3& dir, float maxDist, int steps = 64);

/// @brief Flicker factor (~0.7..1.15, mean ~1) of a fire's light at time `t` — sum of
/// incommensurate sines plus a slow surge, deterministic per seed.
float fireFlicker(float t, unsigned seed);

/// @brief Point light for a fire: placed in the flame center (slightly jittered with the
/// flicker), blackbody color of `temperature * 0.92` (the visible average), intensity
/// `baseIntensity * flicker`, range `range`.
fuhgl::render::Light fireLight(const FireSource& f, float baseIntensity, float range);

} // namespace fuhglgraphics::render
