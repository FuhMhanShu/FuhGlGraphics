#include "fuhglgraphics/render/fire.hpp"

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::render {

namespace {

using fuhgl::math::Vec3;

// piecewise Gaussian lobe of the Wyman/Sloan/Shirley (2013) CIE 1931 fit
float lobe(float x, float mu, float s1, float s2) {
    const float t = (x - mu) / (x < mu ? s1 : s2);
    return std::exp(-0.5f * t * t);
}

Vec3 cieXyz(float nm) {
    const float x = 1.056f * lobe(nm, 599.8f, 37.9f, 31.0f) + 0.362f * lobe(nm, 442.0f, 16.0f, 26.7f) -
                    0.065f * lobe(nm, 501.1f, 20.4f, 26.2f);
    const float y = 0.821f * lobe(nm, 568.8f, 46.9f, 40.5f) + 0.286f * lobe(nm, 530.9f, 16.3f, 31.1f);
    const float z = 1.217f * lobe(nm, 437.0f, 11.8f, 36.0f) + 0.681f * lobe(nm, 459.0f, 26.0f, 13.8f);
    return {x, y, z};
}

// Planck spectral radiance up to a constant factor (wavelength in micrometers)
double planck(double um, double kelvin) {
    constexpr double c2 = 14387.77; // hc/k in um*K
    return 1.0 / (std::pow(um, 5.0) * (std::exp(c2 / (um * kelvin)) - 1.0));
}

Vec3 planckXyz(float kelvin) {
    const double t = std::max(static_cast<double>(kelvin), 100.0);
    double X = 0.0, Y = 0.0, Z = 0.0;
    for (int nm = 380; nm <= 780; nm += 5) {
        const double b = planck(nm * 1e-3, t);
        const Vec3 c = cieXyz(static_cast<float>(nm));
        X += b * c.x;
        Y += b * c.y;
        Z += b * c.z;
    }
    return {static_cast<float>(X), static_cast<float>(Y), static_cast<float>(Z)};
}

} // namespace

fuhgl::math::Vec3 blackbodyRgb(float kelvin) {
    const Vec3 xyz = planckXyz(kelvin);
    const float y = std::max(xyz.y, 1e-30f);
    const float X = xyz.x / y, Y = 1.f, Z = xyz.z / y;
    Vec3 rgb{3.2406f * X - 1.5372f * Y - 0.4986f * Z, -0.9689f * X + 1.8758f * Y + 0.0415f * Z,
             0.0557f * X - 0.2040f * Y + 1.0570f * Z};
    rgb.x = std::max(rgb.x, 0.f);
    rgb.y = std::max(rgb.y, 0.f);
    rgb.z = std::max(rgb.z, 0.f);
    return rgb;
}

float blackbodyLuminance(float kelvin, float referenceKelvin) {
    const float ref = planckXyz(referenceKelvin).y;
    return ref > 0.f ? planckXyz(kelvin).y / ref : 0.f;
}

float airRefractiveIndex(float kelvin) {
    return 1.f + 2.93e-4f * 288.15f / std::max(kelvin, 1.f);
}

float plumeExcessTemperature(const FireSource& f, float z) {
    const float dT = std::max(f.temperature - f.ambient, 0.f);
    const float h = std::max(f.height, 1e-3f);
    if (z < 0.f) return 0.f;
    if (z <= h) return dT * (1.f - 0.45f * z / h); // flame: hottest at the base, ~55 % at the tip
    // buoyant plume above the flame tip: Morton-Taylor-Turner point-source decay ~ z^-5/3,
    // virtual origin chosen so the profile is continuous at the tip
    const float zv = 0.6f * h;
    return dT * 0.55f * std::pow(zv / (zv + (z - h)), 5.f / 3.f);
}

float plumeRadius(const FireSource& f, float z) {
    const float h = std::max(f.height, 1e-3f);
    const float r = std::max(f.radius, 1e-3f);
    if (z <= h) return r * (1.f - 0.55f * std::clamp(z / h, 0.f, 1.f)); // flame tapers to its tip
    return r * 0.45f + 0.12f * (z - h); // entraining plume: b = 6/5 alpha z with alpha ~ 0.1
}

float fireTemperatureAt(const FireSource& f, const fuhgl::math::Vec3& p) {
    const Vec3 q = p - f.position;
    if (q.y < 0.f || q.y > f.height + f.plumeHeight) return f.ambient;
    const float b = plumeRadius(f, q.y);
    const float r2 = (q.x * q.x + q.z * q.z) / (b * b);
    return f.ambient + plumeExcessTemperature(f, q.y) * std::exp(-r2);
}

fuhgl::math::Vec3 heatHazeDeflection(const FireSource& f, const fuhgl::math::Vec3& origin,
                                     const fuhgl::math::Vec3& dir, float maxDist, int steps) {
    const Vec3 d = fuhgl::math::normalize(dir);
    steps = std::max(steps, 1);
    const float ds = maxDist / static_cast<float>(steps);
    const float h = 0.01f;
    Vec3 eps{0.f, 0.f, 0.f};
    auto nAt = [&](const Vec3& p) { return airRefractiveIndex(fireTemperatureAt(f, p)); };
    for (int i = 0; i < steps; ++i) {
        const Vec3 p = origin + d * ((static_cast<float>(i) + 0.5f) * ds);
        const Vec3 grad{(nAt(p + Vec3{h, 0.f, 0.f}) - nAt(p - Vec3{h, 0.f, 0.f})) / (2.f * h),
                        (nAt(p + Vec3{0.f, h, 0.f}) - nAt(p - Vec3{0.f, h, 0.f})) / (2.f * h),
                        (nAt(p + Vec3{0.f, 0.f, h}) - nAt(p - Vec3{0.f, 0.f, h})) / (2.f * h)};
        // ray equation d/ds (n dr/ds) = grad n  ->  bending = perpendicular part of grad n / n
        const Vec3 perp = grad - d * fuhgl::math::dot(grad, d);
        eps = eps + perp * (ds / nAt(p));
    }
    return eps * f.hazeStrength;
}

float fireFlicker(float t, unsigned seed) {
    const float s = static_cast<float>(seed % 997u) * 0.731f;
    float v = 0.92f;
    v += 0.07f * std::sin(t * 7.3f + s);
    v += 0.05f * std::sin(t * 13.1f + 2.1f * s);
    v += 0.035f * std::sin(t * 23.7f + 0.7f * s);
    v += 0.06f * std::sin(t * 1.7f + 3.3f * s) * std::sin(t * 0.61f + s); // slow surges
    return std::clamp(v, 0.65f, 1.2f);
}

fuhgl::render::Light fireLight(const FireSource& f, float baseIntensity, float range) {
    const float fl = fireFlicker(f.time, f.seed);
    // the light center wanders with the dancing flame tongues
    const float jx = 0.06f * f.radius * std::sin(f.time * 5.1f + static_cast<float>(f.seed));
    const float jz = 0.06f * f.radius * std::sin(f.time * 4.3f + 1.7f * static_cast<float>(f.seed));
    Vec3 col = blackbodyRgb(f.temperature * 0.92f);
    const float m = std::max(col.x, std::max(col.y, col.z));
    if (m > 0.f) col = col * (1.f / m);
    const Vec3 pos = f.position + Vec3{jx, f.height * (0.32f + 0.04f * (fl - 1.f)), jz};
    return fuhgl::render::Light::point(pos, col, baseIntensity * fl * f.intensity, range);
}

} // namespace fuhglgraphics::render
