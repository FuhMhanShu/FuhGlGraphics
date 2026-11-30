// Character pipeline, step 4: separable SSSS (kernel, GLSL pass, CPU reference) and the
// character LOD controller.

#include <fuhglgraphics/character/character_ssss.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace fuhglgraphics::character {

using fuhgl::math::Vec3;
using fuhgl::math::Vec4;

namespace {

constexpr float kTwoPi = 6.28318530718f;

float kernelRange(int n) { return n > 20 ? 3.f : 2.f; }

Vec3 gaussian(float variance, float r, const Vec3& falloff) {
    Vec3 g;
    for (int i = 0; i < 3; ++i) {
        const float rr = r / (0.001f + falloff[i]);
        g[i] = std::exp(-(rr * rr) / (2.f * variance)) / (kTwoPi * variance);
    }
    return g;
}

} // namespace

// --- kernel -----------------------------------------------------------------------------

Vec3 skinDiffusionProfile(float r, const Vec3& falloff) {
    // sum-of-Gaussians fit of a three-layer skin profile (d'Eon & Luebke; Jimenez): the
    // narrow lobes dominate blue/green, the wide ones red (via the per-channel falloff)
    return gaussian(0.0484f, r, falloff) * 0.100f + gaussian(0.187f, r, falloff) * 0.118f +
           gaussian(0.567f, r, falloff) * 0.113f + gaussian(1.99f, r, falloff) * 0.358f +
           gaussian(7.41f, r, falloff) * 0.078f;
}

SsssKernel computeSsssKernel(int n, const Vec3& strength, const Vec3& falloff) {
    n = std::max(5, n | 1);
    const float range = kernelRange(n);
    const float exponent = 2.f;
    SsssKernel k;
    k.samples.resize(static_cast<std::size_t>(n));
    const float step = 2.f * range / static_cast<float>(n - 1);
    for (int i = 0; i < n; ++i) {
        const float o = -range + static_cast<float>(i) * step;
        const float sign = o < 0.f ? -1.f : 1.f;
        k.samples[static_cast<std::size_t>(i)].w = range * sign * std::pow(std::fabs(o), exponent) / std::pow(range, exponent);
    }
    for (int i = 0; i < n; ++i) {
        const float w0 = i > 0 ? std::fabs(k.samples[static_cast<std::size_t>(i)].w - k.samples[static_cast<std::size_t>(i - 1)].w) : 0.f;
        const float w1 = i < n - 1 ? std::fabs(k.samples[static_cast<std::size_t>(i)].w - k.samples[static_cast<std::size_t>(i + 1)].w) : 0.f;
        const float area = 0.5f * (w0 + w1);
        const Vec3 t = skinDiffusionProfile(k.samples[static_cast<std::size_t>(i)].w, falloff) * area;
        k.samples[static_cast<std::size_t>(i)].x = t.x;
        k.samples[static_cast<std::size_t>(i)].y = t.y;
        k.samples[static_cast<std::size_t>(i)].z = t.z;
    }
    // center sample first (the shader reads it from the unshifted pixel)
    std::rotate(k.samples.begin(), k.samples.begin() + n / 2, k.samples.begin() + n / 2 + 1);
    Vec3 sum{0.f, 0.f, 0.f};
    for (const Vec4& s : k.samples) sum += Vec3{s.x, s.y, s.z};
    for (Vec4& s : k.samples) {
        s.x /= sum.x;
        s.y /= sum.y;
        s.z /= sum.z;
    }
    // strength: blend with the identity kernel per channel
    Vec4& c = k.samples[0];
    c.x = (1.f - strength.x) + strength.x * c.x;
    c.y = (1.f - strength.y) + strength.y * c.y;
    c.z = (1.f - strength.z) + strength.z * c.z;
    for (std::size_t i = 1; i < k.samples.size(); ++i) {
        k.samples[i].x *= strength.x;
        k.samples[i].y *= strength.y;
        k.samples[i].z *= strength.z;
    }
    return k;
}

// --- shaders ----------------------------------------------------------------------------

const char* fullscreenVertexShaderGlsl() {
    return R"GLSL(#version 430 core
out vec2 vUv;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vUv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";
}

std::string ssssFragmentShaderGlsl(int n) {
    n = std::max(5, n | 1);
    std::string s = "#version 430 core\n// Separable SSSS pass (step 4)\n#define SSSS_N " + std::to_string(n) +
                    "\n#define SSSS_RANGE " + std::to_string(kernelRange(n)) + "\n#define SSSS_MAX_WIDTH " +
                    std::to_string(kSsssMaxWidth) + "\n";
    s += R"GLSL(
in vec2 vUv;
out vec4 o;
layout(binding = 0) uniform sampler2D uDiffuse;  // rgb diffuse radiance, a = width / max width
layout(binding = 1) uniform sampler2D uDepth;    // hardware depth
layout(binding = 2) uniform sampler2D uNormal;   // world normal * 0.5 + 0.5
layout(location = 0) uniform vec2 uDir;          // (1,0) horizontal, (0,1) vertical
layout(location = 1) uniform vec2 uNearFar;
layout(location = 2) uniform float uProjScale;   // 1 / tan(fovY / 2)
layout(location = 3) uniform float uAspect;      // width / height
layout(location = 4) uniform vec4 uKernel[SSSS_N];

float linearDepth(vec2 uv) {
    float z = texture(uDepth, uv).r * 2.0 - 1.0;
    return 2.0 * uNearFar.x * uNearFar.y / (uNearFar.y + uNearFar.x - z * (uNearFar.y - uNearFar.x));
}

void main() {
    vec4 cM = texture(uDiffuse, vUv);
    float width = cM.a * SSSS_MAX_WIDTH;
    if (width <= 0.0) { o = cM; return; }               // not skin / far LOD
    float dM = linearDepth(vUv);
    vec3 nM = normalize(texture(uNormal, vUv).xyz * 2.0 - 1.0);
    // world-space scatter width projected at this depth, in uv (x corrected by the aspect)
    vec2 stepUv = uDir * (0.5 * uProjScale * width / dM) / SSSS_RANGE;
    stepUv.x /= uAspect;
    vec3 acc = cM.rgb * uKernel[0].rgb;
    for (int i = 1; i < SSSS_N; ++i) {
        vec2 uv = vUv + uKernel[i].a * stepUv;
        vec4 c = texture(uDiffuse, uv);
        float d = linearDepth(uv);
        vec3 n = normalize(texture(uNormal, uv).xyz * 2.0 - 1.0);
        // follow the surface: reject samples across depth steps, other surface orientations
        // and non-scattering pixels (no bleeding into eyes, hair, clothes, background)
        float reject = clamp(abs(d - dM) / (0.5 * width), 0.0, 1.0);
        reject = max(reject, 1.0 - smoothstep(0.5, 0.9, dot(n, nM)));
        reject = max(reject, c.a > 0.0 ? 0.0 : 1.0);
        acc += uKernel[i].rgb * mix(c.rgb, cM.rgb, reject);
    }
    o = vec4(acc, cM.a);
}
)GLSL";
    return s;
}

void ssssPassCpu(const std::vector<Vec4>& diffuse, const std::vector<float>& depth, const std::vector<Vec3>& normals,
                 int w, int h, bool horizontal, float projScale, const SsssKernel& kernel, std::vector<Vec4>& out) {
    out = diffuse;
    const int n = static_cast<int>(kernel.samples.size());
    const float range = kernelRange(n);
    const auto at = [&](int x, int y) {
        return static_cast<std::size_t>(std::clamp(y, 0, h - 1)) * static_cast<std::size_t>(w) +
               static_cast<std::size_t>(std::clamp(x, 0, w - 1));
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::size_t i0 = at(x, y);
            const Vec4 cM = diffuse[i0];
            const float width = cM.w * kSsssMaxWidth;
            if (width <= 0.f) continue;
            const float dM = depth[i0];
            const Vec3 nM = normals[i0];
            const float stepPx = static_cast<float>(h) * 0.5f * projScale * width / dM / range;
            Vec3 acc = Vec3{cM.x, cM.y, cM.z} * Vec3{kernel.samples[0].x, kernel.samples[0].y, kernel.samples[0].z};
            for (int k = 1; k < n; ++k) {
                const int off = static_cast<int>(std::lround(kernel.samples[static_cast<std::size_t>(k)].w * stepPx));
                const std::size_t i = horizontal ? at(x + off, y) : at(x, y + off);
                const Vec4 c = diffuse[i];
                float reject = std::clamp(std::fabs(depth[i] - dM) / (0.5f * width), 0.f, 1.f);
                reject = std::max(reject, 1.f - fuhgl::math::smoothstep(0.5f, 0.9f, fuhgl::math::dot(normals[i], nM)));
                reject = std::max(reject, c.w > 0.f ? 0.f : 1.f);
                const Vec3 col = Vec3{c.x, c.y, c.z} + (Vec3{cM.x, cM.y, cM.z} - Vec3{c.x, c.y, c.z}) * reject;
                acc += col * Vec3{kernel.samples[static_cast<std::size_t>(k)].x, kernel.samples[static_cast<std::size_t>(k)].y,
                                  kernel.samples[static_cast<std::size_t>(k)].z};
            }
            out[i0] = Vec4{acc.x, acc.y, acc.z, cM.w};
        }
}

// --- LOD control ------------------------------------------------------------------------

namespace {

/// @brief Distance band of a LOD: [minDistance, maxDistance).
float lodMin(const CharacterAsset& a, int lod) { return lod <= 0 ? 0.f : a.lods[static_cast<std::size_t>(lod - 1)].maxDistance; }

int distanceLod(const CharacterAsset& a, float d, int current, float hyst) {
    const int target = a.selectLod(d);
    if (current < 0 || current >= static_cast<int>(a.lods.size()) || target == current) return target;
    if (target > current) { // coarser: must clearly pass the far edge of the current band
        const float edge = a.lods[static_cast<std::size_t>(current)].maxDistance;
        return d > edge * (1.f + hyst) ? target : current;
    }
    // finer: must clearly pass the near edge of the current band
    const float edge = lodMin(a, current);
    return d < edge * (1.f - hyst) ? target : current;
}

} // namespace

LodFrame updateCharacterLods(const std::vector<LodRequest>& req, std::vector<LodState>& state, const LodPolicy& pol) {
    LodFrame f;
    state.resize(req.size());
    f.decisions.resize(req.size());
    const float tanHalf = std::tan(0.5f * pol.verticalFovRadians);
    for (std::size_t i = 0; i < req.size(); ++i) {
        const LodRequest& r = req[i];
        LodDecision& d = f.decisions[i];
        if (!r.asset || r.asset->lods.empty()) continue;
        d.lod = distanceLod(*r.asset, r.distance, state[i].lod, pol.hysteresis);
        d.screenFraction = r.boundingRadius / std::max(1e-3f, r.distance * tanHalf);
    }
    // vertex budget: coarsen the farthest characters first
    const auto verts = [&](std::size_t i) {
        return static_cast<std::uint64_t>(req[i].asset->lods[static_cast<std::size_t>(f.decisions[i].lod)].mesh.vertexCount);
    };
    if (pol.vertexBudget > 0) {
        std::vector<std::size_t> order(req.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return req[a].distance > req[b].distance; });
        std::uint64_t total = 0;
        for (std::size_t i = 0; i < req.size(); ++i)
            if (req[i].asset && !req[i].asset->lods.empty()) total += verts(i);
        bool changed = true;
        while (total > pol.vertexBudget && changed) {
            changed = false;
            for (std::size_t i : order) {
                if (!req[i].asset || req[i].asset->lods.empty()) continue;
                if (f.decisions[i].lod + 1 >= static_cast<int>(req[i].asset->lods.size())) continue;
                total -= verts(i);
                ++f.decisions[i].lod;
                total += verts(i);
                changed = true;
                break;
            }
        }
    }
    for (std::size_t i = 0; i < req.size(); ++i) {
        if (!req[i].asset || req[i].asset->lods.empty()) continue;
        LodDecision& d = f.decisions[i];
        state[i].lod = d.lod;
        d.features = req[i].asset->lods[static_cast<std::size_t>(d.lod)].features;
        // screen-size gating: small on screen -> no SSSS / micro detail regardless of the band
        if (d.screenFraction < pol.minSsssScreenFraction) d.features &= ~static_cast<std::uint32_t>(LodSsss);
        if (d.screenFraction < pol.minDetailScreenFraction)
            d.features &= ~static_cast<std::uint32_t>(LodDetailNormals | LodWrinkles | LodEyePom);
        d.vertices = static_cast<std::uint32_t>(verts(i));
        f.totalVertices += d.vertices;
        f.ssssPassNeeded = f.ssssPassNeeded || (d.features & LodSsss) != 0;
    }
    return f;
}

} // namespace fuhglgraphics::character
