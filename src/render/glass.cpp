#include "fuhglgraphics/render/glass.hpp"

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::render {

using fuhgl::math::Vec3;

float fresnelDielectric(float cosI, float ior) {
    cosI = std::clamp(std::fabs(cosI), 0.f, 1.f);
    const float eta = std::max(ior, 1e-4f); // n2 / n1
    const float sinT2 = (1.f - cosI * cosI) / (eta * eta);
    if (sinT2 >= 1.f) return 1.f; // total internal reflection
    const float cosT = std::sqrt(1.f - sinT2);
    const float rs = (cosI - eta * cosT) / (cosI + eta * cosT);
    const float rp = (eta * cosI - cosT) / (eta * cosI + cosT);
    return 0.5f * (rs * rs + rp * rp);
}

float cauchyIor(float iorD, float abbe, float nm) {
    if (abbe <= 0.f) return iorD;
    const float lF = 0.4861f, lC = 0.6563f, lD = 0.5876f; // um
    const float b = (iorD - 1.f) / (abbe * (1.f / (lF * lF) - 1.f / (lC * lC)));
    const float a = iorD - b / (lD * lD);
    const float l = nm * 1e-3f;
    return a + b / (l * l);
}

Vec3 dispersionIors(const GlassMaterial& m) {
    return {cauchyIor(m.ior, m.abbe, 650.f), cauchyIor(m.ior, m.abbe, 550.f), cauchyIor(m.ior, m.abbe, 450.f)};
}

Vec3 glassTransmittance(const GlassMaterial& m, float pathLength) {
    const float d = std::max(m.transmittanceDistance, 1e-5f);
    auto ch = [&](float c) {
        const float sigma = -std::log(std::clamp(c, 1e-4f, 1.f)) / d;
        return std::exp(-sigma * std::max(pathLength, 0.f));
    };
    return {ch(m.transmittanceColor.x), ch(m.transmittanceColor.y), ch(m.transmittanceColor.z)};
}

bool refractDir(const Vec3& incident, const Vec3& n, float eta, Vec3& out) {
    const float cosI = -fuhgl::math::dot(n, incident);
    const float k = 1.f - eta * eta * (1.f - cosI * cosI);
    if (k < 0.f) return false;
    out = incident * eta + n * (eta * cosI - std::sqrt(k));
    return true;
}

float paneLateralShift(float cosI, float ior, float thickness) {
    cosI = std::clamp(cosI, 1e-4f, 1.f);
    const float sinI = std::sqrt(1.f - cosI * cosI);
    const float sinR = sinI / std::max(ior, 1e-4f);
    const float cosR = std::sqrt(std::max(1.f - sinR * sinR, 1e-8f));
    // sin(i - r) = sinI cosR - cosI sinR
    return thickness * (sinI * cosR - cosI * sinR) / cosR;
}

GlassMaterial windowGlass() {
    GlassMaterial m;
    m.ior = 1.52f;
    m.abbe = 58.f;
    m.transmittanceColor = {0.86f, 0.95f, 0.91f}; // iron oxide: green edges
    m.transmittanceDistance = 0.05f;
    m.thickness = 0.004f;
    m.solid = false;
    m.roughness = 0.01f;
    return m;
}

GlassMaterial bottleGlass(const Vec3& color) {
    GlassMaterial m;
    m.ior = 1.52f;
    m.abbe = 55.f;
    m.transmittanceColor = color;
    m.transmittanceDistance = 0.006f;
    m.thickness = 0.005f;
    m.solid = false;
    m.roughness = 0.04f;
    m.tint = {1.f, 1.f, 1.f};
    return m;
}

GlassMaterial crystalGlass() {
    GlassMaterial m;
    m.ior = 1.70f;
    m.abbe = 30.f;
    m.transmittanceColor = {0.97f, 0.98f, 0.99f};
    m.transmittanceDistance = 0.1f;
    m.thickness = 0.2f;
    m.solid = true;
    m.roughness = 0.0f;
    return m;
}

GlassMaterial frostedGlass() {
    GlassMaterial m = windowGlass();
    m.roughness = 0.35f;
    m.transmittanceColor = {0.93f, 0.95f, 0.96f};
    return m;
}

} // namespace fuhglgraphics::render
