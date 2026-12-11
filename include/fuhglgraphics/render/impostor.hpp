#pragma once

/// @file impostor.hpp
/// @brief P4 impostors (Effect::Impostors): far instances of a plant (or any prop) drawn as one
/// camera-facing quad textured with a pre-rendered view of the mesh, instead of the full mesh.
///
/// - `Impostor::bake()` renders the mesh from `views` directions around the vertical axis
///   (orthographic, horizontal, view i looks from azimuth 2*pi*i/views, 0 = +Z) into one atlas
///   row, with the G-buffer pass's face culling: an RGBA8 albedo tile (vertex colour x material
///   albedo/texture, alpha = coverage) and an RGBA8 normal tile (mesh-local normal, alpha =
///   depth relative to the sphere centre along the view). Both are premultiplied by coverage,
///   so filtered / mipmapped samples are divided back (no dark fringes).
/// - At draw time (deferred/impostor.vert/.frag, G-buffer pass) every instance becomes a
///   quad around its bounding sphere that turns about the vertical axis toward the camera. The
///   view direction in the instance's own frame picks the two nearest tiles and crossfades
///   their colour and coverage; the coverage is scaled up with the mip level (far crowns stay
///   dense) and alpha-tested at 0.5. Normal and depth come unfiltered from the nearer view
///   (averaged leaf normals would flatten the light), the normal is rotated to world space and
///   the depth is written per pixel (gl_FragDepth), so shadows, AO and fog see the crown's
///   shape instead of a flat card.
/// - InstanceBatch::setImpostor() adds the impostor as the batch's farthest distance band
///   (GPU culling with distance bands, or the CPU path); while Effect::Impostors is off the
///   batch draws every instance as mesh. Shadows still use the full mesh.
///
/// Assumes instance transforms that rotate about +Y only (yaw) with uniform scale, as the
/// scatter functions produce. `impostorView()` / `impostorViewDir()` are the CPU twins.

#include <fuhgl/math.hpp>

#include <cmath>
#include <memory>

namespace fuhgl {
class Texture;
namespace render {
class Mesh;
class Material;
} // namespace render
} // namespace fuhgl

namespace fuhglgraphics::shader {
class ShaderLibrary;
}

namespace fuhglgraphics::render {

/// @brief Settings of Effect::Impostors (DeferredRenderer::impostors).
struct ImpostorSettings {
    float distanceScale = 1.f; ///< multiplies every batch's impostor distance (quality knob)
};

/// @brief Two nearest atlas views and the blend between them.
struct ImpostorView {
    int first = 0, second = 1;
    float blend = 0.f; ///< 0 = first, 1 = second
};

/// @brief Direction (from the object toward the camera) of atlas view `i` of `views`.
inline fuhgl::math::Vec3 impostorViewDir(int i, int views) {
    const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(views > 0 ? views : 1);
    return {std::sin(a), 0.f, std::cos(a)};
}

/// @brief Views for a camera seen from the object in its own frame (`toCamLocal`, only x/z
/// count): azimuth atan2(x, z) mapped onto the view ring.
inline ImpostorView impostorView(fuhgl::math::Vec3 toCamLocal, int views) {
    ImpostorView v;
    if (views <= 1) return {0, 0, 0.f};
    float a = std::atan2(toCamLocal.x, toCamLocal.z);
    if (a < 0.f) a += 6.2831853f;
    const float f = a / 6.2831853f * static_cast<float>(views);
    const float fl = std::floor(f);
    v.first = static_cast<int>(fl) % views;
    v.second = (v.first + 1) % views;
    v.blend = f - fl;
    return v;
}

/// @brief Bake parameters.
struct ImpostorBakeParams {
    int views = 8;                                     ///< views around the vertical axis (2..32)
    int resolution = 128;                              ///< tile size in pixels
    const fuhgl::render::Material* material = nullptr; ///< albedo / albedo texture (optional)
    fuhgl::math::Vec3 tint{1.f, 1.f, 1.f};             ///< extra albedo factor
};

/// @brief A baked impostor atlas + its billboard quad (needs a GL context; see file doc).
class Impostor {
public:
    Impostor();
    ~Impostor();
    Impostor(const Impostor&) = delete;
    Impostor& operator=(const Impostor&) = delete;
    Impostor(Impostor&&) noexcept;
    Impostor& operator=(Impostor&&) noexcept;

    /// @brief Renders the atlas of `mesh` (its own instance data is ignored). Restores the
    /// default framebuffer binding. `library` = nullptr uses ShaderLibrary::shared().
    bool bake(const fuhgl::render::Mesh& mesh, const ImpostorBakeParams& params = {},
              fuhglgraphics::shader::ShaderLibrary* library = nullptr);
    bool ready() const;

    int views() const;
    int resolution() const;
    /// @brief Object-space bounding sphere of the baked mesh (the quad covers it).
    fuhgl::math::Vec4 sphere() const;
    const fuhgl::Texture& albedo() const;
    const fuhgl::Texture& normal() const;
    /// @brief Unit quad (corners -1..1 in x/y) drawn per instance.
    fuhgl::render::Mesh& quad() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fuhglgraphics::render
