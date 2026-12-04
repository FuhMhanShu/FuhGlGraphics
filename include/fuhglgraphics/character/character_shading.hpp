#pragma once

/// @file character_shading.hpp
/// @brief Character pipeline, step 3: skin and eye pixel shaders (GLSL 4.30) with their
/// uniform layouts, per-LOD shader permutations and CPU mirrors of the BRDF math.
///
/// Both shaders consume the varyings of `skinVertexShaderGlsl()` and write two targets for
/// the step-4 separable SSSS pass:
///   location 0  oDiffuse  = diffuse radiance (albedo applied), a = SSS strength (0 = none)
///   location 1  oSpecular = specular radiance (never blurred)
///   location 2  oNormal   = world normal * 0.5 + 0.5 (SSSS normal weighting)
/// (oDiffuse.a = scatter width / `kSsssMaxWidth`, see character_ssss.hpp)
///
/// Skin: detail normals (pores) triplanar in bind space — they stick to the skin under any
/// pose — faded by camera distance and by the sampled mip level (textureQueryLod);
/// wrinkle maps: 8 vertex masks x expression weights blend a tiling crease normal, rotated
/// per zone (forehead horizontal, glabella vertical, nasolabial along the fold, crow's feet
/// fanning), creases also raise roughness and cavity; cavity + SDF AO shield pores/creases
/// from direct and ambient specular; dual-lobe GGX (broad skin lobe + sharp oily lobe,
/// correlated Smith visibility, Schlick Fresnel F0 = 0.028); thin-part translucency.
/// Eye: separate cornea and iris — refraction of the view ray at the cornea (IOR 1.376),
/// parallax occlusion mapping of the iris height under the limbus plane, clear wet coat
/// specular on the cornea, limbal darkening, tearline/lid AO, zombie milkiness.

#include <fuhglgraphics/character/character_asset.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::character {

// --- extra vertex stream + submeshes ----------------------------------------------------

/// @brief Second static vertex stream of the skinning VS (12 bytes, unorm8 x4 each):
/// location 5 aWrinkle0, location 6 aWrinkle1, location 7 aSurface (cavity, AO,
/// translucency, roughness offset).
struct SurfaceVertex {
    std::uint32_t wrinkle0 = 0, wrinkle1 = 0, surface = 0xFF80FFFFu;
};
static_assert(sizeof(SurfaceVertex) == 12, "SurfaceVertex must stay 12 bytes");

std::vector<SurfaceVertex> packSurfaceVertices(const MeshStreams& mesh);

/// @brief Index buffer reordered into a skin range and an eye range (triangles with >= 2
/// Eye-material vertices are drawn with the eye shader).
struct MaterialSubmeshes {
    std::vector<std::uint32_t> indices;
    std::uint32_t skinFirst = 0, skinCount = 0;
    std::uint32_t eyeFirst = 0, eyeCount = 0;
};
MaterialSubmeshes splitByMaterial(const MeshStreams& mesh);

// --- uniform blocks (std140 mirrors) ----------------------------------------------------

constexpr int kMaxCharacterLights = 8;

/// @brief binding 0 `CharacterLights`: posType.w = 0 directional (xyz = direction the light
/// travels), 1 point (xyz = position); color.w = point light range.
struct LightsUbo {
    float cameraPos[4] = {0.f, 0.f, 0.f, 1.f};
    float skyColor[4] = {0.f, 0.f, 0.f, 0.f};
    float groundColor[4] = {0.f, 0.f, 0.f, 0.f};
    std::int32_t lightCount[4] = {0, 0, 0, 0};
    float lightPosType[kMaxCharacterLights][4] = {};
    float lightColor[kMaxCharacterLights][4] = {};
};
static_assert(sizeof(LightsUbo) == 320, "std140 layout of CharacterLights");

/// @brief binding 1 `SkinParams`.
struct SkinUbo {
    float lobes[4];          ///< roughness0, roughness1, lobe mix, F0
    float detail[4];         ///< strength, tiling (1/m), fade start, fade end (m)
    float wrinkle[4];        ///< strength, tiling (1/m), cavity strength, translucency
    float headCenter[4];     ///< xyz, w = SSS width (m)
    float wrinkleWeights[8]; ///< expression weights per WrinkleChannel
    float wrinkleAngles[8];  ///< crease direction per channel (rad)
    float scatter[4];        ///< falloff rgb, w = SSS strength
    float zombie[4];         ///< decay, wound wetness, 0, 0
    float woundColor[4];
    float tone[4];           ///< freckles, redness, mottle, 0
};
static_assert(sizeof(SkinUbo) == 192, "std140 layout of SkinParams");

/// @brief binding 2 `EyeParams`.
struct EyeUbo {
    float centerL[4];   ///< xyz bind-space center, w = eye radius
    float centerR[4];   ///< xyz, w = iris radius (fraction of the eye radius)
    float iris[4];      ///< pupil radius (fraction of iris), POM depth, cornea IOR, cornea roughness
    float misc[4];      ///< limbus width, tearline AO, milkiness, 0
    float sclera[4];
    float gazeL[4];     ///< bind-space gaze rotation (quaternion xyzw), +Z = straight ahead
    float gazeR[4];
};
static_assert(sizeof(EyeUbo) == 112, "std140 layout of EyeParams");

/// @brief Expression weight per wrinkle channel (max over the targets mapped to it).
std::array<float, 8> wrinkleWeights(const CharacterAsset& asset, const std::vector<float>& morphWeights);

SkinUbo makeSkinUbo(const CharacterAsset& asset, const std::array<float, 8>& wrinkle);
EyeUbo makeEyeUbo(const CharacterAsset& asset, const fuhgl::math::Quat& gazeL = {},
                  const fuhgl::math::Quat& gazeR = {});

/// @brief Lights: camera, hemisphere ambient, up to 8 directional/point lights.
struct CharacterLight {
    bool directional = true;
    fuhgl::math::Vec3 vector{0.f, -1.f, 0.f}; ///< direction (directional) or position (point)
    fuhgl::math::Vec3 color{1.f, 1.f, 1.f};   ///< radiance scale
    float range = 10.f;
};
LightsUbo makeLightsUbo(const fuhgl::math::Vec3& cameraPos, const fuhgl::math::Vec3& sky,
                        const fuhgl::math::Vec3& ground, const std::vector<CharacterLight>& lights);

// --- shader sources (permutations by LOD features) --------------------------------------

/// @brief Skin pixel shader for a LOD (`LodFeature` bits select FEATURE_SSS,
/// FEATURE_DETAIL, FEATURE_WRINKLES, FEATURE_DUAL_LOBE). Samplers: binding 0 detail normal
/// (BC5), binding 1 wrinkle normal (BC5).
std::string skinFragmentShaderGlsl(std::uint32_t lodFeatures);

/// @brief Eye pixel shader (FEATURE_EYE_POM from LodEyePom). Samplers: binding 2 iris
/// albedo (BC7 sRGB), binding 3 iris height (BC4).
std::string eyeFragmentShaderGlsl(std::uint32_t lodFeatures);

// --- CPU mirrors of the shader math (tests, offline previews) ---------------------------

float ggxDistribution(float NdotH, float roughness);
float smithVisibility(float NdotV, float NdotL, float roughness);
/// @brief (1 - mix) * D(r0) V(r0) + mix * D(r1) V(r1) (without Fresnel and NdotL).
float dualLobeSpecular(float NdotV, float NdotL, float NdotH, float r0, float r1, float lobeMix);
/// @brief Detail normal weight from camera distance and sampled mip level.
float detailFade(float distance, float mipLevel, float fadeStart, float fadeEnd);
/// @brief Iris texture uv of an eye surface point (eye-local unit sphere, +Z = gaze) seen
/// from `viewDir` (toward the camera): refraction at the cornea, hit on the limbus plane
/// lowered by `depth`. Returns false outside the cornea cap.
bool irisUv(const fuhgl::math::Vec3& surfacePoint, const fuhgl::math::Vec3& viewDir, float irisRadius,
            float ior, float depth, fuhgl::math::Vec2& uv);

} // namespace fuhglgraphics::character
