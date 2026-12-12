// Unit tests for P3 (no GL context): the Chapman transmittance against a numerical reference,
// sky colours (blue zenith at noon, red-orange sun-side horizon at sunset, dark at night),
// light tint (unchanged at noon, warm and dim at a low sun), the sky ambient, the aerial
// perspective, and the effect registry entries.

#include "test_framework.hpp"

#include <fuhglgraphics/render/atmosphere.hpp>
#include <fuhglgraphics/render/effects.hpp>

#include <cmath>
#include <string>

using namespace fuhglgraphics::render;

namespace {

// reference: brute-force optical depth along the ray (20000 steps)
fuhgl::math::Vec3 numericTransmittance(float hKm, float cosZ) {
    const float r0 = atm::kPlanetRadius + hKm;
    if (atmRaySphere(r0, cosZ, atm::kPlanetRadius) > 0.f) return {0.f, 0.f, 0.f};
    const float tTop = atmRaySphere(r0, cosZ, atm::kTopRadius);
    const int n = 20000;
    const float dt = tTop / n, sinZ = std::sqrt(1.f - cosZ * cosZ);
    const auto br = atm::rayleighScattering();
    const auto bo = atm::ozoneAbsorption();
    double tr = 0, tg = 0, tb = 0;
    for (int i = 0; i < n; ++i) {
        const float t = (i + 0.5f) * dt, x = sinZ * t, y = r0 + cosZ * t;
        const float h = std::sqrt(x * x + y * y) - atm::kPlanetRadius;
        const float dR = std::exp(-h / atm::kRayleighH), dM = std::exp(-h / atm::kMieH), dO = atm::ozoneDensity(h);
        tr += (br.x * dR + atm::kMieExtinction * dM + bo.x * dO) * dt;
        tg += (br.y * dR + atm::kMieExtinction * dM + bo.y * dO) * dt;
        tb += (br.z * dR + atm::kMieExtinction * dM + bo.z * dO) * dt;
    }
    return {static_cast<float>(std::exp(-tr)), static_cast<float>(std::exp(-tg)), static_cast<float>(std::exp(-tb))};
}

fuhgl::math::Vec3 sunAt(float elevationSin) {
    return fuhgl::math::normalize(fuhgl::math::Vec3{std::sqrt(1.f - elevationSin * elevationSin), elevationSin, 0.f});
}

} // namespace

void runAtmosphereTests() {
    CHECK(std::string(effectName(Effect::Atmosphere)) == "atmosphere");
    CHECK(std::string(effectName(Effect::CloudShadows)) == "cloud shadows");
    {
        Effect e = Effect::Taa;
        CHECK(effectFromName("cloud shadows", e) && e == Effect::CloudShadows);
    }
    const AtmosphereSettings s;

    // --- Chapman transmittance vs numerical integration (above ~6 degrees) ---
    for (float c : {1.f, 0.7f, 0.5f, 0.3f, 0.2f, 0.1f}) {
        const auto a = atmTransmittance(0.3f, c, s);
        const auto b = numericTransmittance(0.3f, c);
        const float tol = c >= 0.5f ? 0.02f : 0.06f; // the approximation drifts toward the horizon
        CHECK(std::fabs(a.x - b.x) < tol);
        CHECK(std::fabs(a.y - b.y) < tol);
        CHECK(std::fabs(a.z - b.z) < tol);
    }
    {
        // blue is lost first, longer paths lose more, more haze loses more
        const auto z = atmTransmittance(0.3f, 1.f, s), low = atmTransmittance(0.3f, 0.1f, s);
        CHECK(z.x > z.y && z.y > z.z);
        CHECK(low.x < z.x && low.z < z.z);
        AtmosphereSettings hazy = s;
        hazy.haze = 4.f;
        CHECK(atmTransmittance(0.3f, 0.3f, hazy).y < atmTransmittance(0.3f, 0.3f, s).y);
        CHECK(atmTransmittance(5.f, 0.3f, s).z > atmTransmittance(0.f, 0.3f, s).z); // thinner air up high
    }

    // --- phase functions are normalized over the sphere ---
    {
        double r = 0, m = 0;
        const int n = 4000;
        for (int i = 0; i < n; ++i) {
            const float c = -1.f + 2.f * (i + 0.5f) / n;
            r += atmPhaseRayleigh(c) * 2.0 * atm::kPi * (2.0 / n);
            m += atmPhaseMie(c, 0.8f) * 2.0 * atm::kPi * (2.0 / n);
        }
        CHECK_NEAR(static_cast<float>(r), 1.f, 1e-3f);
        CHECK_NEAR(static_cast<float>(m), 1.f, 2e-2f);
        CHECK(atmPhaseMie(1.f, 0.8f) > 50.f * atmPhaseMie(-1.f, 0.8f)); // strong forward peak
    }

    // --- sky colours ---
    {
        const auto noonZenith = atmSkyRadiance({0.f, 1.f, 0.f}, sunAt(0.95f), 0.f, s);
        CHECK(noonZenith.z > noonZenith.y && noonZenith.y > noonZenith.x); // blue
        CHECK(noonZenith.z > 0.1f && noonZenith.z < 2.f);
        const auto noonHorizon = atmSkyRadiance(fuhgl::math::normalize(fuhgl::math::Vec3{-1.f, 0.05f, 0.f}), sunAt(0.95f), 0.f, s);
        CHECK(noonHorizon.x + noonHorizon.y + noonHorizon.z > noonZenith.x + noonZenith.y + noonZenith.z); // brighter horizon
        const auto sunsetSun = atmSkyRadiance(fuhgl::math::normalize(fuhgl::math::Vec3{1.f, 0.05f, 0.2f}), sunAt(0.03f), 0.f, s);
        CHECK(sunsetSun.x > sunsetSun.y && sunsetSun.y > sunsetSun.z); // red-orange toward the setting sun
        const auto night = atmSkyRadiance({0.f, 1.f, 0.f}, sunAt(-0.3f), 0.f, s);
        CHECK(night.x + night.y + night.z < 0.01f * (noonZenith.x + noonZenith.y + noonZenith.z));
    }

    // --- light tint: neutral at the zenith, warm and dim at a low sun, black below the horizon ---
    {
        const auto zen = atmLightTint({0.f, 1.f, 0.f}, 0.f, s);
        CHECK_NEAR(zen.x, 1.f, 1e-5f);
        CHECK_NEAR(zen.z, 1.f, 1e-5f);
        const auto low = atmLightTint(sunAt(0.05f), 0.f, s);
        CHECK(low.x > low.y && low.y > low.z && low.x < 1.f);
        const auto below = atmLightTint(sunAt(-0.2f), 0.f, s);
        CHECK(below.x < 0.01f && below.z < 0.01f);
    }

    // --- sky ambient: bluish by day, fades at night ---
    {
        const auto day = atmSkyAmbient(sunAt(0.8f), 0.f, s);
        CHECK(day.z > day.x && day.z > 0.05f);
        const auto night = atmSkyAmbient(sunAt(-0.4f), 0.f, s);
        CHECK(night.z < 0.05f * day.z);
    }

    // --- aerial perspective: farther = more in-scatter, less transmittance; 0 km = nothing ---
    {
        const fuhgl::math::Vec3 dir = fuhgl::math::normalize(fuhgl::math::Vec3{1.f, 0.02f, 0.f});
        const auto nearA = atmIntegrate(0.3f, dir, 1.f, sunAt(0.7f), 6, s);
        const auto farA = atmIntegrate(0.3f, dir, 20.f, sunAt(0.7f), 6, s);
        CHECK(farA.inscatter.z > nearA.inscatter.z && farA.transmittance.z < nearA.transmittance.z);
        CHECK(farA.inscatter.z > farA.inscatter.x); // blue haze
        const auto zero = atmIntegrate(0.3f, dir, 0.f, sunAt(0.7f), 6, s);
        CHECK(zero.inscatter.z == 0.f && zero.transmittance.z == 1.f);
    }
    CHECK_NEAR(atmAltitudeKm(200.f, s), 0.5f, 1e-6f);
}
