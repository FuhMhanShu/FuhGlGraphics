#pragma once

/// @file hair_cloth.hpp
/// @brief P6 character surfaces for the deferred renderer: strand hair shading
/// (Effect::HairShading) and cloth shading (Effect::ClothShading), with CPU twins of the shader
/// math (shaders/deferred/lighting/hair_cloth.glsl, shaders/deferred/gbuffer.frag).
///
/// **Tags.** Strand hair is merged into the skinned body mesh (procedural::generateHair), so its
/// vertices are tagged by the texture coordinate instead of a material: hair ribbons write
/// `uv.x = side + kHairUvTag` (side 0..1 across the ribbon), `uv.y` = 0 at the root .. 1 at the
/// tip. Garments (procedural::generateGarment) write `uv.x = arc length [m] + kClothUvTag`,
/// `uv.y` = length down [m]. Tags are only read for untextured materials (their UVs are unused
/// otherwise). Any other material becomes cloth through ClothShadingSettings::materialMask.
///
/// **G-buffer.** Hair and cloth are never emissive, so the emissive target carries the
/// shading model: `a = -1` hair (rgb = world strand tangent, root -> tip), `a = -2` cloth
/// (rgb = 0). Every other pixel keeps `a = 1` and its emission.
///
/// **Hair BSDF** (after Marschner et al. 2003 in the real-time form of Karis 2016): three lobes
/// along the fibre — R (white surface reflection, shifted toward the root), TT (light through
/// the fibre, strong when backlit, tinted twice) and TRT (internal reflection, shifted toward
/// the tip, tinted) — with Gaussian longitudinal widths and approximate azimuthal terms, plus
/// a wrapped multiple-scattering diffuse. The ribbon is split into tapered fibres in the
/// G-buffer pass (`fibers`, dithered edges; TAA resolves them).
///
/// **Cloth.** A procedural plain weave (warp over weft alternating, round thread profiles)
/// perturbs the normal and darkens the gaps in the G-buffer pass (faded out once a thread is
/// smaller than a pixel). Lighting: wrapped diffuse (soft fabric), a damped GGX lobe and the
/// "Charlie" sheen lobe (Estevez & Kulla 2017, Neubelt visibility) — the bright rim of fuzz
/// fibres at grazing angles.

#include <fuhgl/math.hpp>

#include <cmath>
#include <cstdint>

namespace fuhglgraphics::render {

/// @brief uv.x offset of hair ribbon vertices (uv.x in [kHairUvTag, kHairUvTag + 1]).
constexpr float kHairUvTag = -8.f;
/// @brief uv.x offset of garment vertices (uv.x in [kClothUvTag, kClothUvTag + 32)).
constexpr float kClothUvTag = -64.f;

inline bool isHairUv(float u) { return u >= kHairUvTag - 0.25f && u <= kHairUvTag + 1.25f; }
inline bool isClothUv(float u) { return u >= kClothUvTag - 0.25f && u < kClothUvTag + 32.f; }

/// @brief Effect::HairShading settings (DeferredRenderer::hairShading).
struct HairShadingSettings {
    float roughness = 0.32f; ///< longitudinal lobe width (0.1 sleek .. 0.6 frizzy)
    float shift = 0.035f;    ///< cuticle tilt [rad]: R shifts toward the root, TRT toward the tip
    float specular = 1.f;    ///< R lobe strength
    float backlit = 1.f;     ///< TT lobe strength (rim light through backlit hair)
    float scatter = 0.7f;    ///< multiple-scattering diffuse 0..1
    int fibers = 7;          ///< fibres per ribbon in the G-buffer pass (0 = solid ribbons)
};

/// @brief Effect::ClothShading settings (DeferredRenderer::clothShading).
struct ClothShadingSettings {
    std::uint32_t materialMask = 0u; ///< bit i: material ID i is cloth (tagged garments always are)
    float sheen = 1.f;            ///< sheen lobe strength
    float sheenRoughness = 0.5f;  ///< Charlie roughness (0.3 satin .. 1 felt)
    float sheenTint = 0.5f;       ///< 0 white sheen .. 1 sheen in the fabric color
    float wrap = 0.35f;           ///< diffuse wrap (light bleeding around the terminator)
    float specular = 0.35f;       ///< GGX lobe scale (fabric reflects little)
    float weave = 0.7f;           ///< weave normal strength 0..1
    float threadsPerMeter = 180.f; ///< thread density of the weave (garment UVs are in metres)
};

namespace hairdetail {
inline float sat(float x) { return x < 0.f ? 0.f : (x > 1.f ? 1.f : x); }
inline float sq(float x) { return x * x; }
inline float fresnel(float f0, float c) {
    const float m = 1.f - sat(c);
    return f0 + (1.f - f0) * m * m * m * m * m;
}
inline fuhgl::math::Vec3 powv(const fuhgl::math::Vec3& c, float e) {
    return {std::pow(std::fmax(c.x, 1e-4f), e), std::pow(std::fmax(c.y, 1e-4f), e), std::pow(std::fmax(c.z, 1e-4f), e)};
}
} // namespace hairdetail

/// @brief Longitudinal scattering: normalized Gaussian of width `b` at angle `theta`.
inline float hairLongitudinal(float b, float theta) {
    return std::exp(-0.5f * theta * theta / (b * b)) / (2.5066283f * b);
}

/// @brief Hair BSDF x cos for one light: T unit strand tangent, L to the light, V to the eye,
/// `albedo` fibre color (linear). Multiply by the light radiance. CPU twin of hairDirect().
inline fuhgl::math::Vec3 hairBsdf(const fuhgl::math::Vec3& T, const fuhgl::math::Vec3& L,
                                  const fuhgl::math::Vec3& V, const fuhgl::math::Vec3& albedo,
                                  const HairShadingSettings& s) {
    using namespace hairdetail;
    using fuhgl::math::Vec3;
    using fuhgl::math::dot;
    const float n = 1.55f;
    const float f0 = sq((1.f - n) / (1.f + n));
    const float sinL = std::fmax(-1.f, std::fmin(1.f, dot(T, L)));
    const float sinV = std::fmax(-1.f, std::fmin(1.f, dot(T, V)));
    const float cosL = std::sqrt(sat(1.f - sinL * sinL)), cosV = std::sqrt(sat(1.f - sinV * sinV));
    const float cosThetaD = std::fmax(std::sqrt(sat(0.5f + 0.5f * (cosL * cosV + sinL * sinV))), 1e-3f);
    const Vec3 Lp = L - T * sinL, Vp = V - T * sinV;
    const float cosPhi = dot(Lp, Vp) / std::sqrt(dot(Lp, Lp) * dot(Vp, Vp) + 1e-4f);
    const float cosHalfPhi = std::sqrt(sat(0.5f + 0.5f * cosPhi));
    const float r = std::fmax(s.roughness, 0.05f);
    const float b0 = r * r, b1 = 0.5f * r * r, b2 = 2.f * r * r;
    const float a0 = -2.f * s.shift, a1 = s.shift, a2 = 4.f * s.shift;
    const float h = sinL + sinV;
    Vec3 out{0.f, 0.f, 0.f};
    // R: surface reflection (white)
    {
        const float mp = hairLongitudinal(b0, h - a0);
        const float np = 0.25f * cosHalfPhi;
        const float fp = fresnel(f0, std::sqrt(sat(0.5f + 0.5f * dot(L, V))));
        out = out + Vec3{1.f, 1.f, 1.f} * (mp * np * fp * 2.f * s.specular);
    }
    // TT: through the fibre (backlit)
    {
        const float mp = hairLongitudinal(b1, h - a1);
        const float a = 1.f / (1.19f / cosThetaD + 0.36f * cosThetaD);
        const float hh = cosHalfPhi * (1.f + a * (0.6f - 0.8f * cosPhi));
        const float f = fresnel(f0, cosThetaD * std::sqrt(sat(1.f - hh * hh)));
        const float fp = sq(1.f - f);
        const Vec3 tp = powv(albedo, 0.5f * std::sqrt(sat(1.f - sq(hh * a))) / cosThetaD);
        const float np = std::exp(-3.65f * cosPhi - 3.98f);
        out = out + tp * (mp * np * fp * s.backlit);
    }
    // TRT: internal reflection (tinted, toward the tip)
    {
        const float mp = hairLongitudinal(b2, h - a2);
        const float f = fresnel(f0, cosThetaD * 0.5f);
        const float fp = sq(1.f - f) * f;
        const Vec3 tp = powv(albedo, 0.8f / cosThetaD);
        const float np = std::exp(17.f * cosPhi - 16.78f);
        out = out + tp * (mp * np * fp);
    }
    // multiple scattering: wrapped diffuse around the fake normal facing the eye
    {
        Vec3 fn = V - T * sinV;
        const float fl = fuhgl::math::length(fn);
        fn = fl > 1e-5f ? fn / fl : Vec3{0.f, 1.f, 0.f};
        const float wrapNoL = sat((dot(fn, L) + 1.f) * 0.25f);
        const float kajiya = 1.f - std::fabs(sinL);
        const float diffuse = (wrapNoL * 0.67f + kajiya * 0.33f) * s.scatter * 0.31831f;
        const float lum = std::fmax(albedo.x * 0.2126f + albedo.y * 0.7152f + albedo.z * 0.0722f, 1e-4f);
        const Vec3 tint{std::pow(std::fmin(albedo.x / lum, 4.f), 0.25f), std::pow(std::fmin(albedo.y / lum, 4.f), 0.25f),
                        std::pow(std::fmin(albedo.z / lum, 4.f), 0.25f)}; // multiple bounces saturate the color
        const Vec3 sa{std::sqrt(std::fmax(albedo.x, 0.f)), std::sqrt(std::fmax(albedo.y, 0.f)), std::sqrt(std::fmax(albedo.z, 0.f))};
        out = out + Vec3{sa.x * tint.x, sa.y * tint.y, sa.z * tint.z} * diffuse;
    }
    return out;
}

/// @brief "Charlie" sheen distribution (Estevez & Kulla 2017).
inline float clothCharlieD(float roughness, float ndoth) {
    const float r = std::fmax(roughness, 0.07f);
    const float inv = 1.f / r;
    const float sin2 = std::fmax(1.f - ndoth * ndoth, 0.f);
    return (2.f + inv) * std::pow(sin2, inv * 0.5f) / 6.2831853f;
}

/// @brief Neubelt & Pettineo cloth visibility.
inline float clothVisibility(float ndotl, float ndotv) {
    return 1.f / std::fmax(4.f * (ndotl + ndotv - ndotl * ndotv), 1e-4f);
}

/// @brief Sheen lobe x cos for one light (multiply by sheen color and radiance).
inline float clothSheen(const fuhgl::math::Vec3& N, const fuhgl::math::Vec3& L, const fuhgl::math::Vec3& V,
                        float roughness) {
    using fuhgl::math::dot;
    const float ndotl = hairdetail::sat(dot(N, L)), ndotv = hairdetail::sat(dot(N, V));
    if (ndotl <= 0.f) return 0.f;
    const fuhgl::math::Vec3 H = fuhgl::math::normalize(L + V);
    return clothCharlieD(roughness, hairdetail::sat(dot(N, H))) * clothVisibility(ndotl, ndotv) * ndotl;
}

/// @brief Wrapped diffuse factor of soft fabric.
inline float clothWrap(float ndotl, float wrap) {
    return hairdetail::sat((ndotl + wrap) / ((1.f + wrap) * (1.f + wrap)));
}

/// @brief Plain-weave height at thread coordinates (s, t) = uv * threadsPerMeter: warp threads
/// run along t, weft along s, the warp lies on top where floor(s) + floor(t) is even. 0..1.
inline float weaveHeight(float s, float t) {
    const float fs = s - std::floor(s), ft = t - std::floor(t);
    const float pw = std::sin(3.14159265f * fs), pf = std::sin(3.14159265f * ft);
    const bool warpOver = (static_cast<long>(std::floor(s)) + static_cast<long>(std::floor(t))) % 2 == 0;
    return warpOver ? pw * (0.65f + 0.35f * pf) : pf * (0.65f + 0.35f * pw);
}

/// @brief Weave fade: 1 while a thread covers >= ~3 pixels, 0 once it is below a pixel
/// (`threadsPerPixel` = threads per meter x uv change per pixel).
inline float weaveFade(float threadsPerPixel) {
    const float x = hairdetail::sat((threadsPerPixel - 0.33f) / (1.f - 0.33f));
    return 1.f - x * x * (3.f - 2.f * x);
}

} // namespace fuhglgraphics::render
