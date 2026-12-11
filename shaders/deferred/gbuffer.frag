#version 330 core
in vec3 vWorldPos;
in vec3 vWindDelta; // P4: vegetation wind motion (0 for rigid geometry)
in vec3 vNormal;
in vec3 vColor;
in vec2 vUV;
#include "../material/block.glsl" // B2: uAlbedo, uEmissive, uUse*, uParallax*, uMetallic, uRoughness, uAo
uniform sampler2D uMatTex;      // unit kTextureUnitAlbedo (3)
uniform sampler2D uNormalTex;   // unit kTextureUnitNormalMap (4)
uniform vec3 uCamPos;           // POM: camera position for the view ray
uniform sampler2D uHeightTex;  // unit kTextureUnitHeightMap (5)
uniform float uSss;            // G33: subsurface scattering factor 0..1 -> oPbr.a
uniform uint uMaterialId;      // -> GBufferAttachment::MaterialId
uniform mat4 uPrevViewProj;     // previous frame's (jittered) view-projection, for motion vectors
uniform vec2 uResolution;       // internal G-buffer resolution in pixels
uniform int uSpecularAA;        // rendering 2.0: geometric specular AA on/off
uniform int uSrgbAlbedo;        // rendering 2.0: decode sRGB albedo to linear
uniform float uSpecularAAVariance;
uniform float uSpecularAAMax;
uniform sampler2D uSimTex;      // unit kTextureUnitSimFields (2): 12d RGBA16F sim fields (moisture, surfaceWet, vegetation, char)
uniform int uSimTint;           // 12d: per-item opt-in (terrain) -- apply the sim tint in-shader
uniform vec2 uSimGrid;          // sim grid extent in cells (w, h)
uniform vec3 uSimOriginCell;    // sim world origin x/z + cell size
// Material permutations: the four per-material features are runtime branches by default (one
// program for every material). With MAT_STATIC the renderer compiles a variant per feature set
// (MAT_TEX / MAT_NORMAL / MAT_HEIGHT / MAT_SIMTINT as 0 or 1) - the dead branches (and the whole
// parallax march) disappear; the output is identical.
#ifdef MAT_STATIC
#define USE_TEX (MAT_TEX == 1)
#define USE_NORMAL (MAT_NORMAL == 1)
#define USE_HEIGHT (MAT_HEIGHT == 1)
#define USE_SIMTINT (MAT_SIMTINT == 1)
#else
#define USE_TEX (uUseTex == 1)
#define USE_NORMAL (uUseNormalMap == 1)
#define USE_HEIGHT (uUseHeightMap == 1)
#define USE_SIMTINT (uSimTint == 1)
#endif
layout(location = 0) out vec4 oAlbedo;
layout(location = 1) out vec4 oNormal;
layout(location = 2) out vec4 oPbr;
layout(location = 3) out vec4 oEmissive;
layout(location = 4) out vec2 oMotion;
layout(location = 5) out vec4 oMatId;
void main() {
    vec2 uv = vUV;
    vec3 N = normalize(vNormal);
    // tangent frame from screen-space derivatives (no tangent attribute needed)
    vec3 dp1 = dFdx(vWorldPos);
    vec3 dp2 = dFdy(vWorldPos);
    vec2 duv1 = dFdx(vUV);
    vec2 duv2 = dFdy(vUV);
    vec3 T = normalize(dp1 * duv2.y - dp2 * duv1.y);
    vec3 B = normalize(-dp1 * duv2.x + dp2 * duv1.x);
    if (USE_HEIGHT) {
        // parallax occlusion mapping (POM): march the view ray through the height layers
        // in tangent space, then sample albedo/normal at the offset UV (mirrors
        // render/parallax.hpp on the CPU)
        vec3 V = normalize(uCamPos - vWorldPos);
        vec3 viewTS = vec3(dot(T, V), dot(B, V), dot(N, V));
        vec2 p = viewTS.xy / max(viewTS.z, 0.05) * uParallaxScale;
        float layers = float(max(uParallaxLayers, 1));
        vec2 duv = p / layers;
        // height map convention: 1 = surface, 0 = deepest (render/parallax.hpp) -> the ray
        // marches until its depth reaches the surface depth (1 - h). (The loop used to compare
        // against h itself, which inverted every relief: mortar grooves stood out, bricks sank.)
        float layerDepth = 0.0;
        vec2 curUV = uv;
        float d = 1.0 - texture(uHeightTex, curUV).r;
        float prevD = d, prevLayer = 0.0;
        vec2 prevUV = curUV;
        for (int i = 0; i < 64 && float(i) < layers; ++i) {
            if (layerDepth >= d) break;
            prevUV = curUV;
            prevD = d;
            prevLayer = layerDepth;
            curUV -= duv;
            layerDepth += 1.0 / layers;
            d = 1.0 - texture(uHeightTex, curUV).r;
        }
        // occlusion refinement: intersect the ray with the linearized surface between the last
        // two layers (removes the stair-step banding of the plain linear search)
        if (layerDepth > 0.0) {
            float after = d - layerDepth;
            float before = prevD - prevLayer;
            float wgt = after / (after - before + 1e-6);
            curUV = mix(curUV, prevUV, clamp(wgt, 0.0, 1.0));
        }
        uv = curUV;
    }
    vec3 albedo = uAlbedo * vColor;
    if (USE_TEX) albedo *= texture(uMatTex, uv).rgb;
    // 12d: live simulation tint -- the same drought/ash math as WorldSimulation::surfaceTint(),
    // applied in the same stage (authored sRGB space) as the CPU bake it replaces, so both
    // paths render identically for an identical field state
    if (USE_SIMTINT) {
        vec2 suv = clamp((vWorldPos.xz - uSimOriginCell.xy) / (uSimOriginCell.z * uSimGrid), 0.0, 1.0);
        vec4 f = texture(uSimTex, suv); // r = moisture, g = surfaceWet, b = vegetation, a = char
        float greenness = clamp((albedo.y - max(albedo.x, albedo.z)) * 6.0, 0.0, 1.0);
        float dryness = clamp((0.25 - f.r) / 0.2, 0.0, 1.0) * greenness;
        float lum = 0.3 * albedo.x + 0.59 * albedo.y + 0.11 * albedo.z;
        albedo = mix(albedo, vec3(1.25, 1.0, 0.5) * lum, 0.75 * dryness);
        albedo = mix(albedo, vec3(0.045, 0.040, 0.036), 0.9 * clamp(f.a, 0.0, 1.0));
    }
    if (USE_NORMAL) {
        vec3 nTS = texture(uNormalTex, uv).rgb * 2.0 - 1.0;
        N = normalize(T * nTS.x + B * nTS.y + N * nTS.z);
    }
    // rendering 2.0: authored colors (constants, vertex colors, 8-bit textures) are sRGB --
    // decode to linear before lighting (the tonemap pass re-encodes); before, they were lit
    // as if linear and gamma-encoded once more, which washed every scene out
    if (uSrgbAlbedo == 1) albedo = pow(max(albedo, vec3(0.0)), vec3(2.2));
    oAlbedo = vec4(albedo, 1.0);
    oNormal = vec4(N * 0.5 + 0.5, 1.0);
    // geometric specular AA (Tokuyoshi & Kaplanyan 2019): widen alpha^2 by the screen-space
    // variance of the shading normal so sub-pixel normal detail cannot alias into sparkles
    float rough = uRoughness;
    if (uSpecularAA == 1) {
        vec3 dndx = dFdx(N), dndy = dFdy(N);
        float variance = uSpecularAAVariance * (dot(dndx, dndx) + dot(dndy, dndy));
        float kernel = min(2.0 * variance, uSpecularAAMax);
        float a2 = rough * rough * rough * rough;
        rough = sqrt(sqrt(clamp(a2 + kernel, 0.0, 1.0)));
    }
    oPbr = vec4(uMetallic, rough, uAo, uSss); // .a = subsurface factor (G33)
    oEmissive = vec4(uEmissive, 1.0);
    vec2 curUV = gl_FragCoord.xy / uResolution;
    vec4 prevClip = uPrevViewProj * vec4(vWorldPos - vWindDelta, 1.0);
    vec2 prevUV = prevClip.xy / max(abs(prevClip.w), 1e-5) * 0.5 + 0.5;
    if (prevClip.w < 0.0) prevUV = curUV; // behind the previous camera: no motion
    oMotion = prevUV - curUV;
    oMatId = vec4(float(uMaterialId & 255u), float((uMaterialId >> 8) & 255u),
                  float((uMaterialId >> 16) & 255u), float((uMaterialId >> 24) & 255u)) / 255.0;
}
