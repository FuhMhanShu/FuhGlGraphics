#pragma once

/// @file glass.hpp
/// @brief G44 glass / transparent dielectrics for the G3 deferred renderer (Effect::Glass).
///
/// Glass is not written into the G-buffer: glass items are drawn in a forward "glass" pass
/// after the lighting/SSR/water/particle/fire/heat-haze passes, on top of that HDR image:
///  - exact unpolarized dielectric Fresnel (`fresnelDielectric`, incl. total internal
///    reflection) mixes reflection and transmission;
///  - refraction: Snell's law with per-channel IORs from the Cauchy equation fitted to the
///    material's d-line IOR + Abbe number (`cauchyIor`) -> chromatic dispersion; thin panes
///    (`solid = false`) only shift the background laterally (parallel faces, exit ray =
///    entry ray), solid bodies (lenses, crystal balls, bottles of liquid) bend it like a lens
///    — the refracted ray is traced through `thickness` and re-projected onto the screen;
///  - Beer-Lambert absorption over the path length inside the glass tints thick glass more
///    than thin glass (`transmittanceColor` per `transmittanceDistance`);
///  - frosted glass: `roughness` blurs the transmitted image (disk kernel) and widens the
///    GGX highlights; reflections from the sky cubemap + a screen-space lookup of the lit
///    scene (fire reflected in a lantern pane) + GGX highlights of the point lights.
///
/// Limitations (documented): glass behind glass is not seen through glass (items are sorted
/// back to front, each refracts the image without glass), particles/flames IN FRONT of a
/// glass item are covered by it, and glass casts no shadow.

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

namespace fuhglgraphics::render {

/// @brief Optical description of a glass surface.
struct GlassMaterial {
    float ior = 1.52f;            ///< refractive index at the sodium d-line (587.6 nm); crown glass
    float abbe = 58.f;            ///< Abbe number V_d (lower = more dispersion; flint ~ 30, 0 = none)
    fuhgl::math::Vec3 transmittanceColor{0.92f, 0.97f, 0.95f}; ///< color left after `transmittanceDistance`
    float transmittanceDistance = 0.05f; ///< m of glass that produce `transmittanceColor`
    float thickness = 0.004f;     ///< wall thickness (pane) or body diameter (solid), m
    bool solid = false;           ///< false: thin shell (window, bottle wall), true: solid body / lens
    float roughness = 0.02f;      ///< 0 = clear, ~0.3 = frosted
    fuhgl::math::Vec3 tint{1.f, 1.f, 1.f}; ///< surface tint of the reflection (1 = neutral)
    fuhgl::math::Vec3 emissive{0.f, 0.f, 0.f}; ///< e.g. a glowing lamp glass
};

/// @brief One glass draw: mesh + world transform + material.
struct GlassItem {
    const fuhgl::render::Mesh* mesh = nullptr;
    fuhgl::math::Mat4 model{};
    GlassMaterial material;
};

/// @brief Exact Fresnel reflectance (average of s and p polarization) for light going from
/// a medium with index 1 into `ior` (or out of it when `ior` < 1), at the cosine of the
/// incidence angle `cosI`. Returns 1 under total internal reflection.
float fresnelDielectric(float cosI, float ior);

/// @brief Refractive index at wavelength `nm` from the Cauchy equation n = A + B / lambda^2
/// fitted to the d-line index `iorD` (587.6 nm) and the Abbe number V_d = (n_d - 1) /
/// (n_F - n_C) (F = 486.1 nm, C = 656.3 nm). `abbe` <= 0 disables dispersion.
float cauchyIor(float iorD, float abbe, float nm);

/// @brief Per-channel (R = 650 nm, G = 550 nm, B = 450 nm) indices of a material.
fuhgl::math::Vec3 dispersionIors(const GlassMaterial& m);

/// @brief Beer-Lambert transmittance after `pathLength` m inside the material.
fuhgl::math::Vec3 glassTransmittance(const GlassMaterial& m, float pathLength);

/// @brief Snell refraction of the unit direction `incident` at unit normal `n` (pointing
/// against `incident`) with relative index eta = n1 / n2. Returns false on total internal
/// reflection (out left untouched).
bool refractDir(const fuhgl::math::Vec3& incident, const fuhgl::math::Vec3& n, float eta,
                fuhgl::math::Vec3& out);

/// @brief Lateral offset (m) of a ray crossing a flat pane of `thickness` at incidence
/// cosine `cosI` (exit ray parallel to the entry ray): d = t sin(i - r) / cos(r).
float paneLateralShift(float cosI, float ior, float thickness);

/// @brief Presets.
GlassMaterial windowGlass();     ///< 4 mm float glass, faint green edge tint
GlassMaterial bottleGlass(const fuhgl::math::Vec3& color); ///< colored container glass
GlassMaterial crystalGlass();    ///< solid lead crystal: n 1.7, strong dispersion (Abbe 30)
GlassMaterial frostedGlass();    ///< satin-etched pane

} // namespace fuhglgraphics::render
