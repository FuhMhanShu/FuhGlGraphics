#pragma once

/// @file atmosphere.hpp
/// @brief P3 physically based atmosphere (Effect::Atmosphere) and cloud shadows
/// (Effect::CloudShadows).
///
/// Atmosphere: single scattering of a spherical planet atmosphere with Rayleigh (air), Mie
/// (haze, Cornette-Shanks phase) and ozone absorption (Hillaire 2020 coefficients) plus an
/// isotropic multiple-scattering term. The sun transmittance at every sample is analytic
/// (Schüler's Chapman approximation for exponential layers), so no lookup texture is needed.
/// The renderer uses it for
///   - the sky of background pixels (replaces the hand-tuned gradient; clouds, sun disc, moon
///     and stars stay on top),
///   - aerial perspective on the geometry (distant hills fade into blue haze; `aerialScale`
///     stretches world metres into air metres so the haze shows at game distances),
///   - the colour of directional lights (warm and dim at a low sun; relative to the zenith, so
///     the authored noon light is unchanged),
///   - the flat ambient (sky irradiance) and the cloud lighting.
/// Cloud shadows: the sun light is attenuated by the optical depth of the volumetric cloud
/// layer above each pixel (the clouds of Effect::Sky, driven by the weather).
///
/// All functions here are pure CPU twins of shaders/deferred/lighting/atmosphere.glsl
/// (unit-testable, no GL). Units: kilometres, coefficients per km.

#include <fuhgl/math/vec.hpp>

#include <cmath>

namespace fuhglgraphics::render {

/// @brief Effect::Atmosphere settings (DeferredRenderer::atmosphere).
struct AtmosphereSettings {
    float rayleigh = 1.f;        ///< air density multiplier (blue sky, blue distance haze)
    float haze = 1.f;            ///< Mie aerosol multiplier (white-ish haze, sun halo); 2..4 = summer haze
    float ozone = 1.f;           ///< ozone multiplier (deep blue zenith at twilight)
    float mieG = 0.8f;           ///< Mie phase asymmetry (forward scattering around the sun)
    float multiScatter = 0.5f;   ///< isotropic multiple-scattering share (brighter horizon / twilight)
    float sunIntensity = 3.f;    ///< sun illuminance the sky is lit with (match the sun light intensity)
    float skyExposure = 2.5f;    ///< scale of the sky radiance (single scattering + this ~ measured clear-sky brightness)
    float groundAltitude = 300.f; ///< world y = 0 is this many metres above sea level
    float aerialScale = 4.f;     ///< air metres per world metre for the aerial perspective (1 = physical)
    float aerialStrength = 1.f;  ///< 0 = no aerial perspective on the geometry
    bool tintSunLight = true;    ///< colour directional lights by the atmosphere transmittance
    bool ambientFromSky = true;  ///< set the flat ambient from the sky irradiance
    float ambientStrength = 1.f; ///< scale of the sky ambient
    int skySteps = 16;           ///< view-ray samples for the sky (4..48)
    int aerialSteps = 6;         ///< view-ray samples for the aerial perspective (2..16)
};

/// @brief Cloud shadow settings (Effect::CloudShadows, DeferredRenderer::cloudShadows).
struct CloudShadowSettings {
    float strength = 0.85f;      ///< 0..1: how dark a fully covered spot gets
    int samples = 4;             ///< samples along the sun ray through the cloud slab (2..8)
};

namespace atm {
constexpr float kPlanetRadius = 6360.f;   ///< km
constexpr float kTopRadius = 6460.f;      ///< km (100 km atmosphere)
constexpr float kRayleighH = 8.f;         ///< km scale height
constexpr float kMieH = 1.2f;             ///< km scale height
constexpr float kMieScattering = 3.996e-3f; ///< per km at sea level
constexpr float kMieExtinction = 4.44e-3f;  ///< per km
constexpr float kOzoneColumn = 15.f;      ///< km: integral of the ozone tent profile (25 km +- 15 km)
constexpr float kPi = 3.14159265358979f;
inline fuhgl::math::Vec3 rayleighScattering() { return {5.802e-3f, 13.558e-3f, 33.1e-3f}; }
inline fuhgl::math::Vec3 ozoneAbsorption() { return {0.650e-3f, 1.881e-3f, 0.085e-3f}; }
inline float ozoneDensity(float hKm) {
    const float d = 1.f - std::fabs(hKm - 25.f) / 15.f;
    return d > 0.f ? d : 0.f;
}
} // namespace atm

/// @brief Chapman function times the density at height: relative optical depth of an
/// exponential layer along a ray from altitude `h` (in scale heights) with zenith cosine
/// `cosZ`, planet radius X (in scale heights). Multiply by scale height * coefficient.
/// Schüler, "An Approximation to the Chapman Grazing-Incidence Function" (GPU Pro 3).
/// GLSL twin: atmChapman().
inline float atmChapman(float X, float h, float cosZ) {
    const float c = std::sqrt(X + h);
    if (cosZ >= 0.f) return c / (c * cosZ + 1.f) * std::exp(-h);
    const float sinZ = std::sqrt(std::fmax(0.f, 1.f - cosZ * cosZ));
    const float x0 = sinZ * (X + h);
    const float c0 = std::sqrt(x0);
    const float up = c / (c * -cosZ + 1.f) * std::exp(-h);
    return 2.f * c0 * std::exp(X - x0) - up;
}

/// @brief Transmittance from altitude hKm toward the top of the atmosphere along a ray with
/// zenith cosine cosZ (rays into the planet give ~0). GLSL twin: atmTransmittance().
inline fuhgl::math::Vec3 atmTransmittance(float hKm, float cosZ, const AtmosphereSettings& s) {
    using namespace atm;
    hKm = hKm < 0.f ? 0.f : hKm;
    const float chR = atmChapman(kPlanetRadius / kRayleighH, hKm / kRayleighH, cosZ);
    const float chM = atmChapman(kPlanetRadius / kMieH, hKm / kMieH, cosZ);
    const float vertR = atmChapman(kPlanetRadius / kRayleighH, hKm / kRayleighH, 1.f);
    const float airmass = std::fmin(chR / std::fmax(vertR, 1e-12f), 60.f); // ozone path relative to vertical
    const fuhgl::math::Vec3 br = rayleighScattering(), bo = ozoneAbsorption();
    const float ozoneAbove = hKm < 40.f ? 1.f : 0.f;
    fuhgl::math::Vec3 tau;
    tau.x = br.x * kRayleighH * chR * s.rayleigh + kMieExtinction * kMieH * chM * s.haze +
            bo.x * kOzoneColumn * airmass * ozoneAbove * s.ozone;
    tau.y = br.y * kRayleighH * chR * s.rayleigh + kMieExtinction * kMieH * chM * s.haze +
            bo.y * kOzoneColumn * airmass * ozoneAbove * s.ozone;
    tau.z = br.z * kRayleighH * chR * s.rayleigh + kMieExtinction * kMieH * chM * s.haze +
            bo.z * kOzoneColumn * airmass * ozoneAbove * s.ozone;
    return {std::exp(-tau.x), std::exp(-tau.y), std::exp(-tau.z)};
}

/// @brief Rayleigh phase function. GLSL twin: atmPhaseR().
inline float atmPhaseRayleigh(float cosT) { return 3.f / (16.f * atm::kPi) * (1.f + cosT * cosT); }

/// @brief Cornette-Shanks Mie phase function. GLSL twin: atmPhaseM().
inline float atmPhaseMie(float cosT, float g) {
    const float g2 = g * g;
    const float den = std::pow(std::fmax(1.f + g2 - 2.f * g * cosT, 1e-6f), 1.5f);
    return 3.f / (8.f * atm::kPi) * (1.f - g2) * (1.f + cosT * cosT) / ((2.f + g2) * den);
}

/// @brief Distance (km) from a point at radius r with zenith cosine mu to a sphere of radius
/// R (outside hit), or -1 when missed.
inline float atmRaySphere(float r, float mu, float R) {
    const float b = r * mu;
    const float c = r * r - R * R;
    const float disc = b * b - c;
    if (disc < 0.f) return -1.f;
    const float sq = std::sqrt(disc);
    const float t0 = -b - sq, t1 = -b + sq;
    if (t0 > 0.f) return t0;
    return t1 > 0.f ? t1 : -1.f;
}

/// @brief Result of a scattering integral: in-scattered radiance per unit sun illuminance and
/// the transmittance along the segment.
struct AtmScatter {
    fuhgl::math::Vec3 inscatter{0.f, 0.f, 0.f};
    fuhgl::math::Vec3 transmittance{1.f, 1.f, 1.f};
};

/// @brief Single (+ isotropic multiple) scattering along a view ray from altitude hKm in
/// direction `dir` (unit, y up) over `maxKm` (clamped to the atmosphere top / the ground),
/// sun direction `sunDir` (unit, towards the sun). GLSL twin: atmIntegrate().
inline AtmScatter atmIntegrate(float hKm, fuhgl::math::Vec3 dir, float maxKm, fuhgl::math::Vec3 sunDir,
                               int steps, const AtmosphereSettings& s) {
    using namespace atm;
    AtmScatter out;
    const float r0 = kPlanetRadius + (hKm < 0.001f ? 0.001f : hKm);
    const float mu = dir.y;
    float tTop = atmRaySphere(r0, mu, kTopRadius);
    const float tGround = atmRaySphere(r0, mu, kPlanetRadius);
    if (tGround > 0.f) tTop = tGround;
    if (tTop <= 0.f) return out;
    const float tMax = std::fmin(maxKm, tTop);
    const int n = steps < 1 ? 1 : steps;
    const float dt = tMax / static_cast<float>(n);
    const float cosT = dir.x * sunDir.x + dir.y * sunDir.y + dir.z * sunDir.z;
    const float iso = s.multiScatter / (4.f * kPi);
    const float phR = atmPhaseRayleigh(cosT) + iso, phM = atmPhaseMie(cosT, s.mieG) + iso;
    const fuhgl::math::Vec3 br = rayleighScattering(), bo = ozoneAbsorption();
    fuhgl::math::Vec3 T{1.f, 1.f, 1.f}, L{0.f, 0.f, 0.f};
    for (int i = 0; i < n; ++i) {
        const float t = (static_cast<float>(i) + 0.5f) * dt;
        // position relative to the planet centre (camera above the origin, y up)
        const float px = dir.x * t, py = r0 + dir.y * t, pz = dir.z * t;
        const float r = std::sqrt(px * px + py * py + pz * pz);
        const float h = r - kPlanetRadius;
        const float cosS = (px * sunDir.x + py * sunDir.y + pz * sunDir.z) / r;
        const float dR = std::exp(-h / kRayleighH) * s.rayleigh;
        const float dM = std::exp(-h / kMieH) * s.haze;
        const float dO = ozoneDensity(h) * s.ozone;
        const fuhgl::math::Vec3 sigS{br.x * dR, br.y * dR, br.z * dR};
        const float sigM = kMieScattering * dM;
        const fuhgl::math::Vec3 sigT{br.x * dR + kMieExtinction * dM + bo.x * dO,
                                     br.y * dR + kMieExtinction * dM + bo.y * dO,
                                     br.z * dR + kMieExtinction * dM + bo.z * dO};
        const fuhgl::math::Vec3 Ts = atmTransmittance(h, cosS, s);
        const float sc[3] = {sigS.x * phR + sigM * phM, sigS.y * phR + sigM * phM, sigS.z * phR + sigM * phM};
        const float st[3] = {sigT.x, sigT.y, sigT.z};
        const float ts[3] = {Ts.x, Ts.y, Ts.z};
        float* Lc[3] = {&L.x, &L.y, &L.z};
        float* Tc[3] = {&T.x, &T.y, &T.z};
        for (int c = 0; c < 3; ++c) {
            const float e = std::exp(-st[c] * dt);
            const float seg = st[c] > 1e-9f ? (1.f - e) / st[c] : dt; // analytic integral over the step
            *Lc[c] += *Tc[c] * sc[c] * ts[c] * seg;
            *Tc[c] *= e;
        }
    }
    out.inscatter = L;
    out.transmittance = T;
    return out;
}

/// @brief Altitude (km) of a world-space height (metres) under the settings.
inline float atmAltitudeKm(float worldY, const AtmosphereSettings& s) {
    const float h = (s.groundAltitude + worldY) * 0.001f;
    return h < 0.001f ? 0.001f : h;
}

/// @brief Sky radiance of a view direction (sun illuminance included, before skyExposure).
inline fuhgl::math::Vec3 atmSkyRadiance(fuhgl::math::Vec3 dir, fuhgl::math::Vec3 sunDir, float camWorldY,
                                        const AtmosphereSettings& s) {
    // below the horizon: the sky at the horizon (no planet-ground band in the background)
    if (dir.y < 0.f) {
        const float lxz = std::sqrt(dir.x * dir.x + dir.z * dir.z);
        dir = lxz > 1e-5f ? fuhgl::math::Vec3{dir.x / lxz, 0.f, dir.z / lxz} : fuhgl::math::Vec3{1.f, 0.f, 0.f};
    }
    const AtmScatter a = atmIntegrate(atmAltitudeKm(camWorldY, s), dir, 1e9f, sunDir, s.skySteps, s);
    const float k = s.sunIntensity * s.skyExposure;
    return a.inscatter * k;
}

/// @brief Colour factor of a directional light toward `lightDir` (unit, towards the light):
/// transmittance at the camera altitude relative to the zenith (noon light keeps its colour).
inline fuhgl::math::Vec3 atmLightTint(fuhgl::math::Vec3 lightDir, float camWorldY, const AtmosphereSettings& s) {
    const float h = atmAltitudeKm(camWorldY, s);
    const fuhgl::math::Vec3 t = atmTransmittance(h, lightDir.y, s);
    const fuhgl::math::Vec3 z = atmTransmittance(h, 1.f, s);
    return {t.x / std::fmax(z.x, 1e-6f), t.y / std::fmax(z.y, 1e-6f), t.z / std::fmax(z.z, 1e-6f)};
}

/// @brief Flat ambient (irradiance / pi on an upward surface) from the sky hemisphere:
/// 6 elevation rings x 8 azimuths. Used for the scene ambient and the cloud shade colour.
inline fuhgl::math::Vec3 atmSkyAmbient(fuhgl::math::Vec3 sunDir, float camWorldY, const AtmosphereSettings& s) {
    fuhgl::math::Vec3 e{0.f, 0.f, 0.f};
    float wsum = 0.f;
    AtmosphereSettings q = s;
    q.skySteps = 8;
    for (int i = 0; i < 6; ++i) {
        const float el = (static_cast<float>(i) + 0.5f) / 6.f * (atm::kPi * 0.5f);
        const float cy = std::sin(el), cr = std::cos(el);
        for (int j = 0; j < 8; ++j) {
            const float az = (static_cast<float>(j) + 0.5f) / 8.f * 2.f * atm::kPi;
            const fuhgl::math::Vec3 d{cr * std::cos(az), cy, cr * std::sin(az)};
            const float w = cy * cr; // cos(theta) * solid-angle weight of the ring
            e = e + atmSkyRadiance(d, sunDir, camWorldY, q) * w;
            wsum += w;
        }
    }
    // mean cos-weighted radiance = E / pi
    return wsum > 0.f ? e * (1.f / wsum) * (s.ambientStrength) : e;
}

} // namespace fuhglgraphics::render
