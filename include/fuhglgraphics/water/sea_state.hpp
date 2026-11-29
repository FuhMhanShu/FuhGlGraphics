#pragma once

/// @file sea_state.hpp
/// @brief G43 sea state ("Seegang"): computes a physically based wave field from wind
/// speed, fetch and water depth and turns it into the Gerstner waves of a
/// water::WaterSurface.
///
/// Pipeline (all pure CPU, deterministic per seed, unit-testable without GL):
///  1. Wind: `beaufortToWindSpeed()` (U10 = 0.836 * B^1.5 m/s) or a direct U10.
///  2. Fetch-limited growth (CEM / JONSWAP relations, capped at the fully developed sea):
///     g*Hs/U^2 = 0.0016 * sqrt(X), g*Tp/U = 0.286 * X^(1/3), X = min(g*F/U^2, 2.2e4).
///  3. Spectrum: JONSWAP S(w) = a g^2 w^-5 exp(-5/4 (wp/w)^4) gamma^r (gamma = 3.3),
///     scaled so its zeroth moment m0 equals Hs^2 / 16.
///  4. Discretization into N log-spaced frequency bands from 0.7 wp up to 6 wp (or the
///     shortest wave the mesh resolves): a_i = sqrt(2 S(w_i) dw_i) rescaled so that
///     sum a_i^2 / 2 = m0 — in the saturation range every band adds the same slope, so the
///     short steep wind waves are present; random phases, directions drawn from a
///     frequency-dependent cos^2s((theta - theta_wind) / 2) spreading (Mitsuyasu); every
///     component is a trochoid with horizontal factor Q (`choppiness`).
///  5. Dispersion: w^2 = g k tanh(k h) (finite depth, solved by Newton) gives the wavelength
///     and phase speed of every component — long swell runs faster than short chop.
///  6. Breaking: whitecap coverage W = 3.84e-6 * U^3.41 (Monahan & O'Muircheartaigh) drives
///     the Jacobian foam of the water shader; Douglas sea-state code from Hs.

#include "water_surface.hpp"

#include <fuhgl/math.hpp>

#include <vector>

namespace fuhglgraphics::water {

/// @brief Standard gravity in m/s^2.
inline constexpr float kGravity = 9.81f;

/// @brief Input of the sea-state model.
struct SeaState {
    float windSpeed = 8.f;                    ///< U10, wind speed 10 m above the surface, m/s
    fuhgl::math::Vec2 windDirection{1.f, 0.f}; ///< direction the wind blows TO (local XZ plane)
    float fetchKm = 200.f;   ///< distance over which the wind blows over open water, km
    float depth = 0.f;       ///< water depth in m (<= 0: deep water, tanh(kh) -> 1)
    float spreading = 10.f;  ///< directional spreading s_max (large = long-crested swell)
    float gamma = 3.3f;      ///< JONSWAP peak enhancement (1 = Pierson-Moskowitz)
    float choppiness = -1.f; ///< trochoid factor Q of every component 0..1 (1 = true Gerstner wave;
                             ///< < 0: derived from the wind, 0.55 + 0.05 * Beaufort)
    float swellHeight = 0.f; ///< extra long-period swell component height in m (0 = none)
    float swellPeriod = 12.f; ///< swell period in s
    fuhgl::math::Vec2 swellDirection{1.f, 0.3f}; ///< swell propagation direction
    float minWavelength = 0.f; ///< shortest generated wave in m (0 = no limit); applySeaState()
                               ///< sets it to 4 grid cells of the surface mesh (anti-aliasing)
    unsigned seed = 1u;      ///< phases / directions (deterministic)
};

/// @brief Integral parameters derived from a SeaState.
struct SeaStateStats {
    float significantHeight = 0.f; ///< Hs in m (mean of the highest third of the waves)
    float peakPeriod = 0.f;        ///< Tp in s
    float peakOmega = 0.f;         ///< 2 pi / Tp
    float peakWavelength = 0.f;    ///< wavelength of the spectral peak (with dispersion), m
    float whitecapCoverage = 0.f;  ///< fraction of the surface covered by breaking foam 0..1
    int douglas = 0;               ///< Douglas sea-state code 0..9
    bool fullyDeveloped = false;   ///< true when the fetch no longer limits the growth
};

/// @brief Beaufort number (0..12, fractional allowed) -> wind speed U10 in m/s.
float beaufortToWindSpeed(float beaufort);
/// @brief Inverse of beaufortToWindSpeed().
float windSpeedToBeaufort(float windSpeed);

/// @brief Wavenumber k for angular frequency `omega` at water `depth` (<= 0: deep water):
/// solves omega^2 = g k tanh(k depth) with Newton iterations.
float dispersionWavenumber(float omega, float depth);

/// @brief JONSWAP spectral density S(omega) (m^2 s) with the Phillips constant `alpha`.
float jonswap(float omega, float peakOmega, float alpha, float gamma);

/// @brief Whitecap coverage fraction for wind speed U10 (Monahan & O'Muircheartaigh 1980),
/// clamped to [0, 1].
float whitecapCoverage(float windSpeed);

/// @brief Douglas sea-state code (0 = calm/glassy .. 9 = phenomenal) for Hs in m.
int douglasSeaState(float significantHeight);

/// @brief Human-readable name of a Douglas code (English, e.g. "rough").
const char* douglasName(int code);

/// @brief Integral statistics (Hs, Tp, peak wavelength, whitecaps) of a sea state.
SeaStateStats seaStateStats(const SeaState& s);

/// @brief Generates `count` Gerstner waves (<= WaterSurface::kMaxWaves) that realize the
/// sea state: equal-energy JONSWAP components with dispersion-correct speeds, spread
/// directions and random phases. Deterministic for a given seed.
std::vector<GerstnerWave> generateSeaWaves(const SeaState& s, int count = WaterSurface::kMaxWaves);

/// @brief Applies a sea state to a water surface: waves (generateSeaWaves), whitecap
/// coverage, foam and choppiness-dependent shading. Returns the derived statistics.
SeaStateStats applySeaState(WaterSurface& surface, const SeaState& s,
                            int count = WaterSurface::kMaxWaves);

} // namespace fuhglgraphics::water
