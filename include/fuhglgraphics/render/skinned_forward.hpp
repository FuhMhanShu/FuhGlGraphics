#pragma once

/// @file skinned_forward.hpp
/// @brief Draws GPU-skinned figures into a forward picture: the path for OpenGL 3.1, GLES 3.0 and small
/// graphics chips, where the G-buffer pass (`Effect::GpuSkinning`) is not available. Needs no storage buffer,
/// no compute, no geometry or tessellation shader.
///
/// Draw after `ForwardRenderer::render()` into the same target; figures and scene share the depth buffer.
/// Limits: one directional light, no shadows yet, neither cast nor received.
/// Cost: one draw call per part, one 16 KB uniform buffer per figure; the vertex work follows the indices drawn.

#include <fuhglgraphics/anim/gpu_skinner.hpp>

#include <fuhgl/math.hpp>

#include <cstddef>
#include <memory>

namespace fuhgl { class Camera; class Texture; }

namespace fuhglgraphics::render {

/// @brief Index range of a skinner with one material.
struct SkinnedPart {
    int first = 0, count = 0;
    fuhgl::math::Vec3 color{1.f, 1.f, 1.f};    ///< linear, multiplied with the vertex colour
    float roughness = 0.6f;
    float softness = 0.f;                      ///< light that wraps around the edge; skin about 0.3
    const fuhgl::Texture* texture = nullptr;   ///< optional RGBA8 colour texture (display values)
    float alphaCutoff = 0.f;                   ///< > 0: alpha is coverage, pixels below are left out
    float bump = 0.f;                          ///< else alpha is height: metres from 0 to 1, e.g. pores, folds
    bool twoSided = false;                     ///< strands, open hems
};

/// @brief One figure. The pointers are borrowed until draw() returns.
struct SkinnedFigure {
    const anim::GpuSkinner* skinner = nullptr; ///< its palette must be uploaded
    fuhgl::math::Mat4 model{};
    const SkinnedPart* parts = nullptr;
    std::size_t partCount = 0;
};

struct SkinnedLighting {
    fuhgl::math::Vec3 toLight{0.4f, 0.8f, 0.45f}; ///< direction towards the light, any length
    fuhgl::math::Vec3 light{1.05f, 0.98f, 0.88f};
    fuhgl::math::Vec3 sky{0.20f, 0.23f, 0.28f};   ///< ambient light from above
    fuhgl::math::Vec3 ground{0.09f, 0.08f, 0.07f};///< ambient light from below
    fuhgl::math::Vec3 fogColor{0.f, 0.f, 0.f};    ///< as ForwardRenderer::setFog()
    float fogDensity = 0.f;
};

/// @brief Owns the program; create once on the render thread, destroy before the context.
class SkinnedForwardPass {
public:
    SkinnedForwardPass();
    ~SkinnedForwardPass();
    SkinnedForwardPass(const SkinnedForwardPass&) = delete;
    SkinnedForwardPass& operator=(const SkinnedForwardPass&) = delete;

    bool create();
    bool isReady() const;
    /// @brief Draws into the bound framebuffer and viewport. Sets depth test, depth writes and back-face
    /// culling as the forward pipeline does. Returns the number of triangles submitted.
    std::size_t draw(const fuhgl::Camera& camera, float aspect, const SkinnedLighting& lighting,
                     const SkinnedFigure* figures, std::size_t count);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fuhglgraphics::render
