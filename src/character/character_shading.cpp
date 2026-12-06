// Character pipeline, step 3: skin + eye pixel shaders (GLSL 4.30, LOD permutations),
// uniform blocks, submesh split and CPU mirrors of the BRDF / iris refraction.

#include "fuhglgraphics/shader/embedded_shaders.hpp"
#include <fuhglgraphics/character/character_shading.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::character {

using fuhgl::math::Quat;
using fuhgl::math::Vec2;
using fuhgl::math::Vec3;

namespace {

constexpr float kPi = 3.14159265358979f;

void set4(float o[4], float a, float b, float c, float d) { o[0] = a; o[1] = b; o[2] = c; o[3] = d; }

/// @brief Inserts permutation defines right after the #version line.
std::string withDefines(const char* src, std::uint32_t f, bool eye) {
    std::string defs;
    if (!eye) {
        if (f & LodSsss) defs += "#define FEATURE_SSS 1\n";
        if (f & LodDetailNormals) defs += "#define FEATURE_DETAIL 1\n";
        if (f & LodWrinkles) defs += "#define FEATURE_WRINKLES 1\n";
        if (f & LodDualLobe) defs += "#define FEATURE_DUAL_LOBE 1\n";
    } else if (f & LodEyePom) {
        defs += "#define FEATURE_EYE_POM 1\n";
    }
    std::string s = src;
    const std::size_t nl = s.find('\n');
    s.insert(nl + 1, defs);
    return s;
}

// shared GLSL: varyings, lights, BRDF helpers
const char* kCommon = shader::embeddedSource("character/common.glsl");

const char* kSkinMain = shader::embeddedSource("character/skin_main.glsl");

const char* kEyeMain = shader::embeddedSource("character/eye_main.glsl");

} // namespace

// --- streams + submeshes ----------------------------------------------------------------

std::vector<SurfaceVertex> packSurfaceVertices(const MeshStreams& m) {
    std::vector<SurfaceVertex> out(m.vertexCount);
    for (std::uint32_t v = 0; v < m.vertexCount; ++v) {
        if (v < m.wrinkleMask0.size()) out[v].wrinkle0 = m.wrinkleMask0[v];
        if (v < m.wrinkleMask1.size()) out[v].wrinkle1 = m.wrinkleMask1[v];
        if (v < m.surface.size()) out[v].surface = m.surface[v];
    }
    return out;
}

MaterialSubmeshes splitByMaterial(const MeshStreams& m) {
    MaterialSubmeshes s;
    const std::uint8_t eye = 2u;
    std::vector<std::uint32_t> skin, eyes;
    skin.reserve(m.indices.size());
    for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        int e = 0;
        for (int k = 0; k < 3; ++k) e += m.material[m.indices[t + static_cast<std::size_t>(k)]] == eye ? 1 : 0;
        auto& dst = e >= 2 ? eyes : skin;
        dst.insert(dst.end(), m.indices.begin() + static_cast<std::ptrdiff_t>(t), m.indices.begin() + static_cast<std::ptrdiff_t>(t + 3));
    }
    s.skinFirst = 0;
    s.skinCount = static_cast<std::uint32_t>(skin.size());
    s.eyeFirst = s.skinCount;
    s.eyeCount = static_cast<std::uint32_t>(eyes.size());
    s.indices = std::move(skin);
    s.indices.insert(s.indices.end(), eyes.begin(), eyes.end());
    return s;
}

// --- uniforms ---------------------------------------------------------------------------

std::array<float, 8> wrinkleWeights(const CharacterAsset& a, const std::vector<float>& w) {
    std::array<float, 8> out{};
    for (std::size_t t = 0; t < a.morphTargets.size() && t < w.size(); ++t) {
        const int c = a.morphTargets[t].wrinkleChannel;
        if (c < 0 || c >= 8) continue;
        out[static_cast<std::size_t>(c)] = std::max(out[static_cast<std::size_t>(c)], std::clamp(w[t], 0.f, 1.f));
    }
    return out;
}

SkinUbo makeSkinUbo(const CharacterAsset& a, const std::array<float, 8>& wr) {
    const SkinMaterial& s = a.materials.skin;
    const ZombieMaterial& z = a.materials.zombie;
    SkinUbo u{};
    set4(u.lobes, s.lobeRoughness0, s.lobeRoughness1, s.lobeMix, s.specularF0);
    set4(u.detail, s.detailNormalStrength, s.detailTiling, s.detailFadeStart, s.detailFadeEnd);
    set4(u.wrinkle, s.wrinkleStrength, s.wrinkleTiling, s.cavityStrength, s.translucency);
    set4(u.headCenter, s.headCenter.x, s.headCenter.y, s.headCenter.z, s.sssWidth);
    for (int i = 0; i < 8; ++i) {
        u.wrinkleWeights[i] = wr[static_cast<std::size_t>(i)];
        u.wrinkleAngles[i] = s.wrinkleAngle[static_cast<std::size_t>(i)];
    }
    set4(u.scatter, s.scatterFalloff.x, s.scatterFalloff.y, s.scatterFalloff.z, 1.f);
    set4(u.zombie, z.decay, z.woundWetness, 0.f, 0.f);
    set4(u.woundColor, z.woundColor.x, z.woundColor.y, z.woundColor.z, 1.f);
    set4(u.tone, s.freckles, s.redness, s.mottle, 0.f);
    return u;
}

EyeUbo makeEyeUbo(const CharacterAsset& a, const Quat& gl, const Quat& gr) {
    const EyeMaterial& e = a.materials.eye;
    EyeUbo u{};
    set4(u.centerL, e.centerL.x, e.centerL.y, e.centerL.z, e.eyeRadius);
    set4(u.centerR, e.centerR.x, e.centerR.y, e.centerR.z, e.irisRadius);
    set4(u.iris, e.pupilRadius, e.irisDepth, e.corneaIor, e.corneaRoughness);
    set4(u.misc, e.limbusWidth, e.tearlineAo, e.milkiness, 0.f);
    set4(u.sclera, e.scleraColor.x, e.scleraColor.y, e.scleraColor.z, 1.f);
    set4(u.gazeL, gl.x, gl.y, gl.z, gl.w);
    set4(u.gazeR, gr.x, gr.y, gr.z, gr.w);
    return u;
}

LightsUbo makeLightsUbo(const Vec3& cam, const Vec3& sky, const Vec3& ground, const std::vector<CharacterLight>& lights) {
    LightsUbo u{};
    set4(u.cameraPos, cam.x, cam.y, cam.z, 1.f);
    set4(u.skyColor, sky.x, sky.y, sky.z, 0.f);
    set4(u.groundColor, ground.x, ground.y, ground.z, 0.f);
    const int n = std::min<int>(kMaxCharacterLights, static_cast<int>(lights.size()));
    u.lightCount[0] = n;
    for (int i = 0; i < n; ++i) {
        const CharacterLight& l = lights[static_cast<std::size_t>(i)];
        set4(u.lightPosType[i], l.vector.x, l.vector.y, l.vector.z, l.directional ? 0.f : 1.f);
        set4(u.lightColor[i], l.color.x, l.color.y, l.color.z, l.range);
    }
    return u;
}

// --- shader sources ---------------------------------------------------------------------

std::string skinFragmentShaderGlsl(std::uint32_t f) {
    const std::string src = std::string("#version 430 core\n// Character skin pixel shader (step 3)\n") + kCommon + kSkinMain;
    return withDefines(src.c_str(), f, false);
}

std::string eyeFragmentShaderGlsl(std::uint32_t f) {
    const std::string src = std::string("#version 430 core\n// Character eye pixel shader (step 3)\n") + kCommon + kEyeMain;
    return withDefines(src.c_str(), f, true);
}

// --- CPU mirrors ------------------------------------------------------------------------

float ggxDistribution(float NdotH, float r) {
    const float a2 = r * r * r * r;
    const float d = NdotH * NdotH * (a2 - 1.f) + 1.f;
    return a2 / (kPi * d * d);
}

float smithVisibility(float NdotV, float NdotL, float r) {
    const float a2 = r * r * r * r;
    const float gv = NdotL * std::sqrt(NdotV * NdotV * (1.f - a2) + a2);
    const float gl = NdotV * std::sqrt(NdotL * NdotL * (1.f - a2) + a2);
    return 0.5f / std::max(gv + gl, 1e-5f);
}

float dualLobeSpecular(float NdotV, float NdotL, float NdotH, float r0, float r1, float mix) {
    const float l0 = ggxDistribution(NdotH, r0) * smithVisibility(NdotV, NdotL, r0);
    const float l1 = ggxDistribution(NdotH, r1) * smithVisibility(NdotV, NdotL, r1);
    return l0 + (l1 - l0) * mix;
}

float detailFade(float distance, float mip, float fadeStart, float fadeEnd) {
    return (1.f - fuhgl::math::smoothstep(fadeStart, fadeEnd, distance)) * (1.f - fuhgl::math::smoothstep(3.f, 6.f, mip));
}

bool irisUv(const Vec3& p, const Vec3& viewDir, float irisR, float ior, float depth, Vec2& uv) {
    const float rho = std::sqrt(p.x * p.x + p.y * p.y);
    if (p.z <= 0.f || rho > irisR) return false;
    const Vec3 n = fuhgl::math::normalize(p);
    const Vec3 I = fuhgl::math::normalize(viewDir) * -1.f;
    // GLSL refract(I, N, eta)
    const float eta = 1.f / ior;
    const float d = fuhgl::math::dot(n, I);
    const float k = 1.f - eta * eta * (1.f - d * d);
    Vec3 rd = k < 0.f ? n * -1.f : I * eta - n * (eta * d + std::sqrt(k));
    if (rd.z > -1e-3f) rd = n * -1.f;
    const float zPlane = std::sqrt(std::max(1.f - irisR * irisR, 0.f)) - depth;
    const Vec3 hit = p + rd * ((p.z - zPlane) / -rd.z);
    uv = Vec2{hit.x / (2.f * irisR) + 0.5f, hit.y / (2.f * irisR) + 0.5f};
    return true;
}

} // namespace fuhglgraphics::character
