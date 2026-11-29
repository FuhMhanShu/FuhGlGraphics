// Unit tests for G43 sea state, G44 fire/heat haze and G45 glass (pure CPU twins, no GL).

#include "test_framework.hpp"

#include <fuhglgraphics/render/effects.hpp>
#include <fuhglgraphics/render/fire.hpp>
#include <fuhglgraphics/render/glass.hpp>
#include <fuhglgraphics/scene/scene.hpp>
#include <fuhglgraphics/water/sea_state.hpp>

#include <cmath>
#include <string>

using namespace fuhglgraphics;
using fuhgl::math::Vec2;
using fuhgl::math::Vec3;

namespace {
bool near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }
} // namespace

void runFxPhysicsTests() {
    // ---------------- G43 sea state ----------------
    {
        // Beaufort <-> U10 round trip, Beaufort 6 ~ 12.3 m/s
        CHECK(near(water::beaufortToWindSpeed(6.f), 12.29f, 0.05f));
        CHECK(near(water::windSpeedToBeaufort(water::beaufortToWindSpeed(4.3f)), 4.3f, 1e-3f));
        // deep-water dispersion: omega^2 = g k
        const float w = 1.2f;
        CHECK(near(water::dispersionWavenumber(w, 0.f), w * w / water::kGravity, 1e-6f));
        // finite depth: omega^2 = g k tanh(k h) holds, and shallow waves are shorter (k larger)
        const float k = water::dispersionWavenumber(w, 3.f);
        CHECK(near(water::kGravity * k * std::tanh(k * 3.f), w * w, 1e-4f));
        CHECK(k > w * w / water::kGravity);
        // JONSWAP: peak at wp, gamma enhances it
        const float wp = 0.8f;
        CHECK(water::jonswap(wp, wp, 0.01f, 3.3f) > water::jonswap(0.7f * wp, wp, 0.01f, 3.3f));
        CHECK(water::jonswap(wp, wp, 0.01f, 3.3f) > water::jonswap(wp, wp, 0.01f, 1.f) * 3.f);
        // whitecaps grow with the wind, none in light air
        CHECK(water::whitecapCoverage(2.f) == 0.f);
        CHECK(water::whitecapCoverage(15.f) > water::whitecapCoverage(10.f));
        CHECK(near(water::whitecapCoverage(10.f), 3.84e-6f * std::pow(10.f, 3.41f), 1e-6f));
        // Douglas codes
        CHECK(water::douglasSeaState(0.f) == 0);
        CHECK(water::douglasSeaState(0.3f) == 2);
        CHECK(water::douglasSeaState(3.f) == 5);
        CHECK(water::douglasSeaState(20.f) == 9);
        CHECK(std::string(water::douglasName(5)) == "rough");
    }
    {
        // fetch-limited growth: more fetch -> higher, longer waves, capped when fully developed
        water::SeaState s;
        s.windSpeed = 12.f;
        s.fetchKm = 20.f;
        const water::SeaStateStats a = water::seaStateStats(s);
        s.fetchKm = 200.f;
        const water::SeaStateStats b = water::seaStateStats(s);
        s.fetchKm = 5000.f;
        const water::SeaStateStats c = water::seaStateStats(s);
        s.fetchKm = 50000.f;
        const water::SeaStateStats d = water::seaStateStats(s);
        CHECK(b.significantHeight > a.significantHeight);
        CHECK(b.peakPeriod > a.peakPeriod);
        CHECK(c.fullyDeveloped && d.fullyDeveloped && !a.fullyDeveloped);
        CHECK(near(c.significantHeight, d.significantHeight, 1e-5f));
        // fully developed Hs ~ 0.24 U^2 / g (CEM)
        CHECK(near(c.significantHeight, 0.237f * 144.f / 9.81f, 0.05f));
        // peak wavelength from deep-water dispersion: L = g T^2 / (2 pi)
        CHECK(near(c.peakWavelength, 9.81f * c.peakPeriod * c.peakPeriod / (2.f * fuhgl::math::kPi),
                   0.01f * c.peakWavelength));
    }
    {
        // generated waves: count, determinism, energy (m0 = Hs^2/16 -> sum a^2/2), dispersion
        water::SeaState s;
        s.windSpeed = water::beaufortToWindSpeed(6.f);
        s.fetchKm = 300.f;
        s.seed = 9u;
        const auto w1 = water::generateSeaWaves(s, 24);
        const auto w2 = water::generateSeaWaves(s, 24);
        CHECK(w1.size() == 24);
        bool same = true;
        float m0 = 0.f;
        bool dispersionOk = true, sortedish = true;
        for (std::size_t i = 0; i < w1.size(); ++i) {
            same = same && w1[i].phase == w2[i].phase && w1[i].wavelength == w2[i].wavelength;
            m0 += 0.5f * w1[i].amplitude * w1[i].amplitude;
            const float k = 2.f * fuhgl::math::kPi / w1[i].wavelength;
            const float omega = k * w1[i].speed;
            dispersionOk = dispersionOk && near(omega * omega, water::kGravity * k, 1e-3f * omega * omega);
            if (i > 0) sortedish = sortedish && w1[i].wavelength <= w1[i - 1].wavelength + 1e-4f;
        }
        CHECK(same);
        CHECK(dispersionOk);
        CHECK(sortedish); // equal-energy bins in ascending frequency -> descending wavelength
        const water::SeaStateStats st = water::seaStateStats(s);
        CHECK(near(4.f * std::sqrt(m0), st.significantHeight, 0.02f * st.significantHeight));
        s.seed = 10u;
        const auto w3 = water::generateSeaWaves(s, 24);
        CHECK(w3[0].phase != w1[0].phase);
        // the mesh-resolution limit removes waves shorter than minWavelength
        s.minWavelength = 6.f;
        for (const auto& g : water::generateSeaWaves(s, 24)) CHECK(g.wavelength >= 6.f * 0.99f);
    }
    {
        // applySeaState + surface sampling: storm seas have whitecaps and bigger waves;
        // sampleHeight inverts the horizontal displacement
        water::WaterSurface calm, storm;
        water::SeaState s;
        s.windSpeed = water::beaufortToWindSpeed(2.f);
        const auto a = water::applySeaState(calm, s, 16);
        s.windSpeed = water::beaufortToWindSpeed(9.f);
        const auto b = water::applySeaState(storm, s, 16);
        CHECK(b.significantHeight > 10.f * a.significantHeight);
        CHECK(storm.whitecapCoverage > calm.whitecapCoverage);
        CHECK(storm.maxWaveHeight() > calm.maxWaveHeight());
        storm.time = 3.7f;
        Vec3 n;
        const Vec2 xz{4.f, -2.f};
        const float h = storm.sampleHeight(xz, &n);
        // find the grid point that lands on xz by brute force and compare heights
        Vec3 pos;
        Vec2 p0 = xz;
        for (int i = 0; i < 40; ++i) {
            water::evalGerstner(storm.waves.data(), static_cast<int>(storm.waves.size()), storm.time, p0, pos, nullptr);
            p0 = p0 - Vec2{pos.x - xz.x, pos.z - xz.y};
        }
        CHECK(near(h, pos.y, 1e-3f));
        CHECK(n.y > 0.f && near(fuhgl::math::length(n), 1.f, 1e-4f));
        // Jacobian: undisturbed surface = 1, folding somewhere on a stormy sea
        water::WaterSurface flat;
        CHECK(near(flat.jacobianAt({1.f, 2.f}), 1.f, 1e-6f));
        float jmin = 1.f, jminCalm = 1.f;
        for (int i = 0; i < 400; ++i) {
            jmin = std::min(jmin, storm.jacobianAt({i * 0.37f, i * 0.91f}));
            jminCalm = std::min(jminCalm, calm.jacobianAt({i * 0.37f, i * 0.91f}));
        }
        CHECK(jmin < 0.85f);
        CHECK(jmin < jminCalm); // choppier crests fold further
        CHECK(jmin < storm.foamJacobianStart); // whitecaps actually appear
    }

    // ---------------- G44 fire / heat haze ----------------
    {
        // blackbody: low T reddish, ~6500 K near white, high T bluish; luminance ~ T^n rises
        const Vec3 c1 = render::blackbodyRgb(1200.f);
        const Vec3 c2 = render::blackbodyRgb(6500.f);
        const Vec3 c3 = render::blackbodyRgb(15000.f);
        CHECK(c1.x > c1.y && c1.y > c1.z);
        CHECK(near(c2.x, c2.z, 0.12f) && near(c2.y, 1.f, 0.1f));
        CHECK(c3.z > c3.x);
        // normalized to luminance 1
        const float y = 0.2126f * c1.x + 0.7152f * c1.y + 0.0722f * c1.z;
        CHECK(near(y, 1.f, 0.03f));
        CHECK(near(render::blackbodyLuminance(1500.f, 1500.f), 1.f, 1e-5f));
        CHECK(render::blackbodyLuminance(1800.f) > 3.f);
        CHECK(render::blackbodyLuminance(1000.f) < 0.05f);
        // Gladstone-Dale: hot air has a lower refractive index
        CHECK(near(render::airRefractiveIndex(288.15f), 1.000293f, 1e-6f));
        CHECK(render::airRefractiveIndex(1000.f) < render::airRefractiveIndex(300.f));
    }
    {
        render::FireSource f;
        f.position = {0.f, 0.f, 0.f};
        f.height = 1.f;
        f.temperature = 1500.f;
        // plume: hottest at the base center, decays with height (z^-5/3) and radius
        CHECK(render::fireTemperatureAt(f, {0.f, 0.05f, 0.f}) > 1400.f);
        CHECK(render::fireTemperatureAt(f, {0.f, 2.f, 0.f}) < render::fireTemperatureAt(f, {0.f, 1.2f, 0.f}));
        CHECK(render::fireTemperatureAt(f, {2.f, 0.5f, 0.f}) < f.ambient + 1.f);
        CHECK(near(render::fireTemperatureAt(f, {0.f, -0.5f, 0.f}), f.ambient, 1e-4f));
        const float e1 = render::plumeExcessTemperature(f, 2.f), e2 = render::plumeExcessTemperature(f, 3.f);
        CHECK(e1 > e2 && e2 > 0.f);
        // continuous at the flame tip
        CHECK(near(render::plumeExcessTemperature(f, 1.f), render::plumeExcessTemperature(f, 1.0001f), 1.f));
        CHECK(render::plumeRadius(f, 3.f) > render::plumeRadius(f, 1.5f));
        // haze: a horizontal ray through the plume beside its axis is bent toward the
        // cooler (denser) air, i.e. away from the hot axis; a ray far away is not bent
        const Vec3 eps = render::heatHazeDeflection(f, {0.12f, 1.5f, -3.f}, {0.f, 0.f, 1.f}, 6.f, 128);
        CHECK(eps.x > 0.f);
        CHECK(std::fabs(eps.z) < 1e-9f); // perpendicular to the ray only
        const float mag = fuhgl::math::length(eps);
        CHECK(mag > 1e-6f && mag < 1e-2f); // physical order of magnitude: ~1e-4 rad
        const Vec3 none = render::heatHazeDeflection(f, {5.f, 1.5f, -3.f}, {0.f, 0.f, 1.f}, 6.f, 64);
        CHECK(fuhgl::math::length(none) < 1e-9f);
        f.hazeStrength = 2.f;
        const Vec3 eps2 = render::heatHazeDeflection(f, {0.12f, 1.5f, -3.f}, {0.f, 0.f, 1.f}, 6.f, 128);
        CHECK(near(eps2.x, 2.f * eps.x, 1e-7f));
        // flicker stays bounded with mean ~1, light is warm (blackbody) and flickers
        float lo = 10.f, hi = 0.f, mean = 0.f;
        for (int i = 0; i < 2000; ++i) {
            const float v = render::fireFlicker(i * 0.013f, 3u);
            lo = std::min(lo, v);
            hi = std::max(hi, v);
            mean += v / 2000.f;
        }
        CHECK(lo >= 0.65f && hi <= 1.2f && hi - lo > 0.15f);
        CHECK(near(mean, 0.92f, 0.06f));
        f.time = 1.3f;
        const fuhgl::render::Light l = render::fireLight(f, 50.f, 12.f);
        CHECK(l.type == fuhgl::render::LightType::Point);
        CHECK(near(l.color.x, 1.f, 1e-5f) && l.color.z < l.color.y && l.color.y < l.color.x);
        CHECK(l.position.y > 0.f && l.position.y < f.height);
    }

    // ---------------- G45 glass ----------------
    {
        // Fresnel: normal incidence ((n-1)/(n+1))^2, grazing -> 1, TIR from inside
        CHECK(near(render::fresnelDielectric(1.f, 1.5f), 0.04f, 1e-4f));
        CHECK(render::fresnelDielectric(0.01f, 1.5f) > 0.9f);
        CHECK(render::fresnelDielectric(0.3f, 1.f / 1.5f) == 1.f); // beyond the critical angle
        CHECK(render::fresnelDielectric(0.95f, 1.f / 1.5f) < 0.1f);
        // Cauchy fit reproduces n_d and the Abbe number
        const float nd = render::cauchyIor(1.52f, 58.f, 587.6f);
        const float nF = render::cauchyIor(1.52f, 58.f, 486.1f), nC = render::cauchyIor(1.52f, 58.f, 656.3f);
        CHECK(near(nd, 1.52f, 1e-5f));
        CHECK(near((nd - 1.f) / (nF - nC), 58.f, 0.05f));
        CHECK(render::cauchyIor(1.52f, 0.f, 450.f) == 1.52f);
        const Vec3 iors = render::dispersionIors(render::crystalGlass());
        CHECK(iors.z > iors.y && iors.y > iors.x); // blue bends more
        // Beer-Lambert: transmittanceColor reached after transmittanceDistance
        render::GlassMaterial m = render::bottleGlass({0.2f, 0.6f, 0.3f});
        const Vec3 t = render::glassTransmittance(m, m.transmittanceDistance);
        CHECK(near(t.x, 0.2f, 1e-4f) && near(t.y, 0.6f, 1e-4f));
        const Vec3 t2 = render::glassTransmittance(m, 2.f * m.transmittanceDistance);
        CHECK(near(t2.x, 0.04f, 1e-4f));
        // Snell: sin(i) = n sin(r)
        Vec3 out;
        const Vec3 in = fuhgl::math::normalize(Vec3{std::sin(0.6f), -std::cos(0.6f), 0.f});
        CHECK(render::refractDir(in, {0.f, 1.f, 0.f}, 1.f / 1.5f, out));
        CHECK(near(std::sin(0.6f), 1.5f * out.x, 1e-5f));
        CHECK(!render::refractDir(fuhgl::math::normalize(Vec3{0.9f, -0.1f, 0.f}), {0.f, 1.f, 0.f}, 1.5f, out));
        // pane: no shift at normal incidence, grows with the angle and the thickness
        CHECK(near(render::paneLateralShift(1.f, 1.5f, 0.01f), 0.f, 1e-6f));
        CHECK(render::paneLateralShift(0.5f, 1.5f, 0.01f) > render::paneLateralShift(0.8f, 1.5f, 0.01f));
        CHECK(near(render::paneLateralShift(0.5f, 1.5f, 0.02f), 2.f * render::paneLateralShift(0.5f, 1.5f, 0.01f), 1e-6f));
        CHECK(render::frostedGlass().roughness > render::windowGlass().roughness);
    }

    // ---------------- registry + scene components ----------------
    {
        CHECK(std::string(render::effectName(render::Effect::Glass)) == "glass");
        CHECK(std::string(render::effectName(render::Effect::Fire)) == "fire");
        CHECK(std::string(render::effectName(render::Effect::HeatHaze)) == "heat haze");
        render::Effect e;
        CHECK(render::effectFromName("heat haze", e) && e == render::Effect::HeatHaze);
        CHECK(render::effectSupported(render::Effect::Glass, 3, 3));

        scene::Scene sc;
        fuhgl::FirstPersonCamera cam;
        scene::Node& fn = sc.root().createChild("fire");
        fn.translation = {2.f, 1.f, 0.f};
        auto& fc = fn.attach<scene::FireComponent>();
        fc.fire.position = {0.f, 0.5f, 0.f};
        fc.update(0.5f);
        CHECK(near(fc.fire.time, 0.5f, 1e-6f));
        scene::Node& gn = sc.root().createChild("glass");
        gn.translation = {0.f, 3.f, 0.f};
        fuhgl::render::Mesh dummy; // never drawn here
        auto& gc = gn.attach<scene::GlassComponent>();
        gc.mesh = &dummy;
        gc.material = render::windowGlass();
        sc.root().createChild("cam").attach<scene::CameraComponent>().camera = &cam;
        scene::FrameData frame;
        sc.fillFrame(frame, nullptr, 64, 64);
        CHECK(frame.fires.size() == 1);
        CHECK(near(frame.fires[0].position.x, 2.f, 1e-5f) && near(frame.fires[0].position.y, 1.5f, 1e-5f));
        CHECK(frame.view.lights.size() == 1); // the fire light
        CHECK(frame.glass.size() == 1);
        CHECK(near(frame.glass[0].model(3, 1), 3.f, 1e-5f));
        CHECK(frame.view.items.empty()); // glass stays out of the G-buffer items
    }
}
