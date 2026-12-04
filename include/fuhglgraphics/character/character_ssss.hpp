#pragma once

/// @file character_ssss.hpp
/// @brief Character pipeline, step 4: separable screen-space subsurface scattering
/// (after Jimenez et al., "Separable Subsurface Scattering", 2015) and the LOD control logic.
///
/// SSSS: the skin pixel shader writes diffuse radiance (albedo applied) with the scatter
/// width in alpha (0 = no scattering: eyes, hair, cloth-free bone, far LODs) plus the
/// world normal in a third target. Two 1D passes (horizontal, vertical) convolve the diffuse
/// target with a kernel sampled from a sum-of-Gaussians skin diffusion profile whose
/// per-channel falloff makes red scatter furthest. The kernel footprint is the world-space
/// scatter width projected at the pixel's depth; samples across depth discontinuities fall
/// back to the center color ("follow surface"), samples on differently oriented surfaces
/// (normal similarity) and on non-scattering pixels contribute the center color as well, so
/// nothing bleeds across silhouettes, lips/eyes or clothes. Specular is added afterwards.
///
/// LOD control: distance bands with hysteresis (no popping at the band edges), projected
/// screen size, a per-frame vertex budget (the farthest characters are coarsened first) and
/// feature gating (SSSS / detail normals / wrinkles off beyond 10 m or below a screen size);
/// the SSSS passes are skipped when no visible character needs them.

#include <fuhglgraphics/character/character_asset.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::character {

// --- kernel -----------------------------------------------------------------------------

/// @brief Separable kernel: sample 0 is the center; xyz = per-channel weight, w = offset in
/// units of the projected scatter width (range [-3, 3] or [-2, 2]).
struct SsssKernel {
    std::vector<fuhgl::math::Vec4> samples;
};

/// @brief Skin diffusion profile (sum of 5 Gaussians, variances in mm^2) at radius r for a
/// per-channel falloff.
fuhgl::math::Vec3 skinDiffusionProfile(float r, const fuhgl::math::Vec3& falloff);

/// @brief Builds the kernel: `sampleCount` odd (>= 5), offsets spaced quadratically (dense
/// near the center), weights = profile x sample area, normalized per channel, then blended
/// with the identity by `strength` (per channel).
SsssKernel computeSsssKernel(int sampleCount, const fuhgl::math::Vec3& strength,
                             const fuhgl::math::Vec3& falloff);

/// @brief Max scatter width encoded in the diffuse alpha (alpha 1 = this width, meters).
constexpr float kSsssMaxWidth = 0.025f;

/// @brief GLSL 4.30 pixel shader of one separable pass (pair it with
/// `fullscreenVertexShaderGlsl()`). Bindings: sampler 0 diffuse (rgb, a = width / max),
/// sampler 1 depth (non-linear), sampler 2 normal (rgb = world normal * 0.5 + 0.5).
/// Uniforms: vec2 uDir (location 0: (1,0) then (0,1)), vec2 uNearFar (1), float
/// uProjScale (2: 1 / tan(fovY / 2)), float uAspect (3), vec4 uKernel[N] (4..).
std::string ssssFragmentShaderGlsl(int sampleCount);

/// @brief Fullscreen triangle vertex shader (outputs vUv), no vertex buffer needed.
const char* fullscreenVertexShaderGlsl();

/// @brief CPU reference of one separable pass on float images (rgba diffuse, linear depth,
/// unit world normals; row-major, width x height): used by the tests.
void ssssPassCpu(const std::vector<fuhgl::math::Vec4>& diffuse, const std::vector<float>& linearDepth,
                 const std::vector<fuhgl::math::Vec3>& normals, int width, int height, bool horizontal,
                 float projScale, const SsssKernel& kernel, std::vector<fuhgl::math::Vec4>& out);

// --- LOD control ------------------------------------------------------------------------

/// @brief Policy of the LOD controller.
struct LodPolicy {
    float hysteresis = 0.08f;          ///< fraction of a band edge to pass before switching
    float verticalFovRadians = 0.9f;   ///< camera fov (screen-size estimate)
    float minSsssScreenFraction = 0.06f;  ///< projected height / screen height below which SSSS is off
    float minDetailScreenFraction = 0.12f;///< ... detail normals + wrinkles off
    std::uint64_t vertexBudget = 0;    ///< max vertices per frame (0 = unlimited)
};

/// @brief One visible character this frame.
struct LodRequest {
    const CharacterAsset* asset = nullptr;
    float distance = 0.f;      ///< camera to character origin (m)
    float boundingRadius = 1.f;///< bounding sphere radius (m)
};

/// @brief Persistent per-instance state (hysteresis memory).
struct LodState {
    int lod = -1;
};

/// @brief Decision for one character.
struct LodDecision {
    int lod = 0;
    std::uint32_t features = 0;   ///< LodFeature bits after screen-size gating
    std::uint32_t vertices = 0;
    float screenFraction = 0.f;   ///< projected diameter / screen height
};

/// @brief Result of one controller update.
struct LodFrame {
    std::vector<LodDecision> decisions;
    std::uint64_t totalVertices = 0;
    bool ssssPassNeeded = false;  ///< any decision with LodSsss
};

/// @brief Picks LODs + features for all characters of a frame (`state` parallel to
/// `requests`, updated in place).
LodFrame updateCharacterLods(const std::vector<LodRequest>& requests, std::vector<LodState>& state,
                             const LodPolicy& policy);

} // namespace fuhglgraphics::character
