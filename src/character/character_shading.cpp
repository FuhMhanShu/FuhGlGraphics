// Character pipeline, step 3: skin + eye pixel shaders (GLSL 4.30, LOD permutations),
// uniform blocks, submesh split and CPU mirrors of the BRDF / iris refraction.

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
const char* kCommon = R"GLSL(
in vec3 vWorldPos;
in vec3 vNormal;
in vec4 vTangent;
in vec2 vUv;
in vec4 vColor;
flat in uvec2 vMeta;
in vec3 vBindPos;
in vec3 vBindNormal;
in vec4 vSkinRot;
in vec4 vWrinkle0;
in vec4 vWrinkle1;
in vec4 vSurface;

layout(location = 0) out vec4 oDiffuse;   // rgb diffuse radiance, a = SSS strength
layout(location = 1) out vec4 oSpecular;  // rgb specular radiance
layout(location = 2) out vec4 oNormal;    // world normal * 0.5 + 0.5 (SSSS normal weighting)

layout(location = 0) uniform mat4 uModel;

layout(std140, binding = 0) uniform CharacterLights {
    vec4 cameraPos;
    vec4 skyColor;
    vec4 groundColor;
    ivec4 lightCount;
    vec4 lightPosType[8];
    vec4 lightColor[8];
};

const float PI = 3.14159265;

vec3 qRotate(vec4 r, vec3 v) { return v + 2.0 * cross(r.xyz, cross(r.xyz, v) + r.w * v); }
vec3 decodeNormalRG(vec2 rg) {
    vec2 xy = rg * 2.0 - 1.0;
    return vec3(xy, sqrt(max(0.0, 1.0 - dot(xy, xy))));
}
float D_GGX(float NdotH, float r) {
    float a2 = r * r * r * r;
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}
float V_SmithCorrelated(float NdotV, float NdotL, float r) {
    float a2 = r * r * r * r;
    float gv = NdotL * sqrt(NdotV * NdotV * (1.0 - a2) + a2);
    float gl = NdotV * sqrt(NdotL * NdotL * (1.0 - a2) + a2);
    return 0.5 / max(gv + gl, 1e-5);
}
vec3 F_Schlick(vec3 f0, float VdotH) { return f0 + (1.0 - f0) * pow(1.0 - VdotH, 5.0); }
// Karis' analytic environment BRDF (scale, bias)
vec2 envBrdf(float NdotV, float r) {
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 q = r * c0 + c1;
    float a004 = min(q.x * q.x, exp2(-9.28 * NdotV)) * q.x + q.y;
    return vec2(-1.04, 1.04) * a004 + q.zw;
}
// Lagarde: specular occlusion from AO
float specularOcclusion(float NdotV, float ao, float r) {
    return clamp(pow(NdotV + ao, exp2(-16.0 * r - 1.0)) - 1.0 + ao, 0.0, 1.0);
}
vec3 hemisphere(vec3 dir) { return mix(groundColor.rgb, skyColor.rgb, dir.y * 0.5 + 0.5); }
// light i: direction toward the light + radiance
void lightAt(int i, vec3 P, out vec3 L, out vec3 Lc) {
    vec4 pt = lightPosType[i];
    if (pt.w < 0.5) {
        L = normalize(-pt.xyz);
        Lc = lightColor[i].rgb;
    } else {
        vec3 d = pt.xyz - P;
        float d2 = max(dot(d, d), 1e-6);
        L = d * inversesqrt(d2);
        float range = max(lightColor[i].w, 1e-3);
        float win = clamp(1.0 - (d2 * d2) / (range * range * range * range), 0.0, 1.0);
        Lc = lightColor[i].rgb * win * win / d2;
    }
}
// bind-space normal -> world (skin rotation of the vertex, then the model normal matrix)
vec3 bindToWorld(vec3 nb) {
    mat3 nm = transpose(inverse(mat3(uModel)));
    return normalize(nm * qRotate(vSkinRot, nb));
}
)GLSL";

const char* kSkinMain = R"GLSL(
layout(std140, binding = 1) uniform SkinParams {
    vec4 lobes;          // r0, r1, mix, f0
    vec4 detail;         // strength, tiling, fadeStart, fadeEnd
    vec4 wrinkle;        // strength, tiling, cavityStrength, translucency
    vec4 headCenter;     // xyz, sssWidth
    vec4 wrinkleWeights[2];
    vec4 wrinkleAngles[2];
    vec4 scatter;        // falloff rgb, sss strength
    vec4 zombie;         // decay, wetness
    vec4 woundColor;
    vec4 tone;           // freckles, redness, mottle
};

// --- procedural noise in bind space (sticks to the skin in every pose) ---
float hash31(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}
float vnoise(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = mix(mix(hash31(i), hash31(i + vec3(1, 0, 0)), f.x), mix(hash31(i + vec3(0, 1, 0)), hash31(i + vec3(1, 1, 0)), f.x), f.y);
    float b = mix(mix(hash31(i + vec3(0, 0, 1)), hash31(i + vec3(1, 0, 1)), f.x), mix(hash31(i + vec3(0, 1, 1)), hash31(i + vec3(1, 1, 1)), f.x), f.y);
    return mix(a, b, f.z);
}
// Worley F1 + the random value of the nearest cell
vec2 worley(vec3 p) {
    vec3 i = floor(p);
    float best = 9.0, id = 0.0;
    for (int z = -1; z <= 1; ++z)
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x) {
                vec3 c = i + vec3(x, y, z);
                vec3 j = vec3(hash31(c), hash31(c + 17.1), hash31(c + 41.7));
                float d = length(c + j - p);
                if (d < best) { best = d; id = hash31(c + 7.3); }
            }
    return vec2(best, id);
}
// skin color variation: mottling, flush zones, freckles, pore-scale speckle (face + hands)
vec3 skinTone(vec3 albedo, uint region) {
    vec3 p = vBindPos;
    vec3 q = (p - headCenter.xyz) / 0.23;               // head space (head heights)
    float face = region == 1u ? 1.0 : 0.0;
    float exposed = (region == 1u || region == 4u || region == 0u) ? 1.0 : 0.0;
    // low-frequency mottling: luminance + a slight red/yellow hue drift
    float m = vnoise(p * 28.0) * 0.6 + vnoise(p * 75.0) * 0.4 - 0.5;
    albedo *= 1.0 + tone.z * 0.09 * m * exposed;
    albedo = mix(albedo, albedo * vec3(1.04, 0.97, 0.95), clamp(tone.z * m * 2.0, 0.0, 1.0) * exposed);
    // flush: cheeks, nose tip, ears and around the mouth carry more blood
    float cheeks = exp(-((abs(q.x) - 0.17) * (abs(q.x) - 0.17) / 0.006 + (q.y + 0.09) * (q.y + 0.09) / 0.01));
    float nose = exp(-(q.x * q.x / 0.002 + (q.y + 0.14) * (q.y + 0.14) / 0.004)) * step(0.3, q.z);
    float ears = smoothstep(0.32, 0.4, abs(q.x)) * exp(-(q.y + 0.05) * (q.y + 0.05) / 0.02);
    float mouth = exp(-(q.x * q.x / 0.015 + (q.y + 0.3) * (q.y + 0.3) / 0.004)) * 0.5;
    float flush = clamp(cheeks + nose + ears + mouth, 0.0, 1.0) * tone.y * face;
    albedo = mix(albedo, albedo * vec3(1.05, 0.82, 0.8), flush * 0.6);
    // freckles: Worley cells (~4 mm), only some cells, denser on nose bridge and cheeks
    float zone = exp(-(q.x * q.x / 0.06 + (q.y + 0.08) * (q.y + 0.08) / 0.02)) * step(0.2, q.z);
    vec2 w = worley(p * 240.0);
    float spot = smoothstep(0.32, 0.12, w.x) * step(w.y, tone.x * (0.25 + 0.75 * zone));
    albedo = mix(albedo, albedo * vec3(0.74, 0.58, 0.46), spot * face * (0.5 + 0.5 * zone));
    // pore-scale speckle
    albedo *= 0.975 + 0.05 * vnoise(p * 900.0) * exposed;
    return albedo;
}
layout(binding = 0) uniform sampler2D uDetailNormal;
layout(binding = 1) uniform sampler2D uWrinkleNormal;

// strand hair: Kajiya-Kay with two shifted highlights (Scheuermann) along the strand
// tangent — white primary (surface reflection, shifted to the root), hair-colored secondary
// (light through the fiber, shifted to the tip); roots darker (volume self-shadowing)
void shadeHair(vec3 N, vec3 albedo) {
    // split the ribbon into tapered fibers of random length (no flat bands, no cut ends);
    // the per-ribbon seed comes from the strand's color tint
    if (vColor.a < 0.5) { // eyelash: one tapered dark fiber, no splitting
        if (abs(vUv.x - 0.5) > mix(0.5, 0.08, vUv.y)) discard;
    } else {
    float seed = fract(vColor.r * 91.7 + vColor.g * 37.13 + vColor.b * 11.9);
    const float FIBERS = 7.0;
    float t = vUv.x * FIBERS + seed * 3.0;
    float fid = floor(t);
    float r1 = hash31(vec3(fid, seed * 113.0, 1.7)), r2 = hash31(vec3(fid, seed * 71.0, 9.3));
    float halfW = mix(0.42, 0.1, vUv.y) * (0.65 + 0.35 * r1);
    float len = 0.7 + 0.3 * r2;
    if (abs(fract(t) - 0.5) > halfW || vUv.y > len || r1 < 0.1) discard;
    albedo *= 0.85 + 0.3 * r2;
    }
    vec3 T = normalize(vTangent.xyz);
    vec3 V = normalize(cameraPos.xyz - vWorldPos);
    if (dot(N, V) < 0.0) N = -N;                         // double-sided ribbons
    float strandNoise = fract(sin(dot(floor(vBindPos.xz * 900.0), vec2(12.9898, 78.233))) * 43758.5453);
    float rootShade = mix(0.35, 1.0, smoothstep(0.0, 0.6, vUv.y));
    float ao = vSurface.g * rootShade;
    vec3 T1 = normalize(T + N * (-0.12 + 0.08 * strandNoise));
    vec3 T2 = normalize(T + N * (0.18 + 0.08 * strandNoise));
    vec3 diffuse = vec3(0.0), spec = vec3(0.0);
    for (int i = 0; i < lightCount.x; ++i) {
        vec3 L, Lc;
        lightAt(i, vWorldPos, L, Lc);
        float wrap = clamp(dot(N, L) * 0.6 + 0.4, 0.0, 1.0);
        float sinTL = sqrt(max(1.0 - dot(T, L) * dot(T, L), 0.0));
        diffuse += Lc * wrap * mix(0.5, 1.0, sinTL) / PI;
        vec3 H = normalize(L + V);
        float th1 = dot(T1, H), th2 = dot(T2, H);
        float s1 = pow(sqrt(max(1.0 - th1 * th1, 0.0)), 90.0);
        float s2 = pow(sqrt(max(1.0 - th2 * th2, 0.0)), 22.0) * (0.6 + 0.4 * strandNoise);
        spec += Lc * wrap * (vec3(0.16) * s1 + albedo * 0.45 * s2);
    }
    diffuse += hemisphere(N) * 0.8;
    oDiffuse = vec4(diffuse * albedo * ao, 0.0);
    oSpecular = vec4(spec * ao, 1.0);
    oNormal = vec4(N * 0.5 + 0.5, 1.0);
}

void main() {
    uint region = vMeta.x;
    uint material = vMeta.y;
    if (region == 8u) { shadeHair(normalize(vNormal), vColor.rgb); return; }
    vec3 N = normalize(vNormal);
    vec3 nb0 = normalize(vBindNormal);
    vec3 nb = nb0;
    float cavity = vSurface.r;
    float ao = vSurface.g;
    float transl = vSurface.b * wrinkle.w;
    float roughOff = (vSurface.a - 0.5) * 0.8;
    float extraRough = 0.0;
    float viewDist = length(cameraPos.xyz - vWorldPos);

#ifdef FEATURE_WRINKLES
    // wrinkle maps: zone mask x expression weight, crease normal rotated per zone
    vec2 hp = (vBindPos.xy - headCenter.xy) * wrinkle.y;
    vec2 pert = vec2(0.0);
    float crease = 0.0;
    for (int i = 0; i < 8; ++i) {
        float m = i < 4 ? vWrinkle0[i] : vWrinkle1[i - 4];
        float w = wrinkleWeights[i / 4][i % 4];
        float s = m * w;
        if (s <= 0.002) continue;
        float ang = wrinkleAngles[i / 4][i % 4];
        float c = cos(ang), sn = sin(ang);
        vec2 uv = vec2(c * hp.x + sn * hp.y, -sn * hp.x + c * hp.y);
        vec3 t = decodeNormalRG(texture(uWrinkleNormal, uv).rg);
        pert += vec2(c * t.x - sn * t.y, sn * t.x + c * t.y) * s;
        crease += length(t.xy) * s;
    }
    nb = normalize(nb + vec3(pert * wrinkle.x, 0.0));
    extraRough += 0.15 * min(crease, 1.0);
    cavity *= 1.0 - 0.4 * min(crease, 1.0);
#endif

#ifdef FEATURE_DETAIL
    // pores: triplanar in bind space (sticks to the skin), whiteout blend, faded with the
    // camera distance and the sampled mip level (no shimmering when minified)
    vec3 P = vBindPos * detail.y;
    float lod = textureQueryLod(uDetailNormal, P.xy).x;
    float fade = (1.0 - smoothstep(detail.z, detail.w, viewDist)) * (1.0 - smoothstep(3.0, 6.0, lod));
    if (fade > 0.001 && region != 3u) {
        vec3 bw = pow(abs(nb0), vec3(4.0));
        bw /= (bw.x + bw.y + bw.z);
        float k = detail.x * fade;
        vec3 tx = decodeNormalRG(texture(uDetailNormal, P.zy).rg);
        vec3 ty = decodeNormalRG(texture(uDetailNormal, P.xz).rg);
        vec3 tz = decodeNormalRG(texture(uDetailNormal, P.xy).rg);
        tx.xy *= k; ty.xy *= k; tz.xy *= k;
        vec3 nX = vec3(tx.xy + nb.zy, abs(tx.z) * nb.x);
        vec3 nY = vec3(ty.xy + nb.xz, abs(ty.z) * nb.y);
        vec3 nZ = vec3(tz.xy + nb.xy, abs(tz.z) * nb.z);
        nb = normalize(nX.zyx * bw.x + nY.xzy * bw.y + nZ.xyz * bw.z);
        float micro = length(tx.xy) * bw.x + length(ty.xy) * bw.y + length(tz.xy) * bw.z;
        cavity *= 1.0 - 0.35 * clamp(micro, 0.0, 1.0);
    }
#endif
    // apply the bind-space perturbation to the interpolated world normal
    N = normalize(N + (bindToWorld(nb) - bindToWorld(nb0)));

    bool skin = material == 0u && region != 2u && region != 3u && region != 6u;
    bool wound = region == 7u;
    float r0 = clamp(lobes.x + roughOff + extraRough, 0.06, 1.0);
    float r1 = clamp(lobes.y + 0.5 * roughOff + extraRough, 0.04, 1.0);
    if (wound) { r0 *= 1.0 - 0.6 * zombie.y; r1 *= 1.0 - 0.6 * zombie.y; }
    float lobeMix = skin ? lobes.z : 0.0;
    vec3 f0 = vec3(lobes.w);
    vec3 albedo = vColor.rgb;
    if (material == 0u) albedo = skinTone(albedo, region);
    vec3 V = normalize(cameraPos.xyz - vWorldPos);
    float NdotV = max(dot(N, V), 1e-4);
    float specOcc = mix(1.0, cavity, wrinkle.z);

    vec3 diffuse = vec3(0.0);
    vec3 spec = vec3(0.0);
    for (int i = 0; i < lightCount.x; ++i) {
        vec3 L, Lc;
        lightAt(i, vWorldPos, L, Lc);
        float NdotL = dot(N, L);
        diffuse += max(NdotL, 0.0) / PI * Lc;
        if (skin && transl > 0.0) { // back-lit thin parts (red-heavy transmission)
            float back = max(0.3 - NdotL, 0.0) / 1.3 * pow(max(dot(V, -L), 0.0), 2.0);
            diffuse += Lc * transl * back * scatter.rgb / PI;
        }
        if (NdotL > 0.0) {
            vec3 H = normalize(V + L);
            float NdotH = max(dot(N, H), 0.0);
            float VdotH = max(dot(V, H), 0.0);
            float lobe0 = D_GGX(NdotH, r0) * V_SmithCorrelated(NdotV, NdotL, r0);
#ifdef FEATURE_DUAL_LOBE
            float lobe1 = D_GGX(NdotH, r1) * V_SmithCorrelated(NdotV, NdotL, r1);
            float lobe = mix(lobe0, lobe1, lobeMix);
#else
            float lobe = lobe0;
#endif
            spec += F_Schlick(f0, VdotH) * lobe * NdotL * Lc * specOcc;
        }
    }
    // hemisphere ambient: AO on diffuse, specular occlusion (AO x cavity) on reflections
    diffuse += hemisphere(N) * ao;
    vec3 R = reflect(-V, N);
    vec2 ab = envBrdf(NdotV, r0);
    spec += hemisphere(R) * (f0 * ab.x + ab.y) * specularOcclusion(NdotV, ao, r0) * specOcc;

    // alpha = scatter width / 0.025 m for the separable SSSS pass (0 = no scattering)
    float sss = 0.0;
#ifdef FEATURE_SSS
    sss = skin ? clamp(scatter.w * (1.0 - 0.6 * zombie.x) * headCenter.w / 0.025, 0.0, 1.0) : 0.0;
#endif
    oDiffuse = vec4(diffuse * albedo, sss);
    oSpecular = vec4(spec, 1.0);
    oNormal = vec4(N * 0.5 + 0.5, 1.0);
}
)GLSL";

const char* kEyeMain = R"GLSL(
layout(std140, binding = 2) uniform EyeParams {
    vec4 centerL;   // xyz, eye radius
    vec4 centerR;   // xyz, iris radius
    vec4 irisP;     // pupil, POM depth, cornea IOR, cornea roughness
    vec4 misc;      // limbus width, tearline AO, milkiness
    vec4 sclera;
    vec4 gazeL;
    vec4 gazeR;
};
layout(binding = 2) uniform sampler2D uIrisAlbedo;  // sRGB view: returns linear
layout(binding = 3) uniform sampler2D uIrisHeight;

vec4 qConj(vec4 q) { return vec4(-q.xyz, q.w); }

void main() {
    float eyeR = centerL.w, irisR = centerR.w;
    bool left = distance(vBindPos, centerL.xyz) < distance(vBindPos, centerR.xyz);
    vec3 c = left ? centerL.xyz : centerR.xyz;
    vec4 gaze = left ? gazeL : gazeR;
    // eye-local frame: unit sphere, +Z = gaze
    vec3 p = qRotate(qConj(gaze), (vBindPos - c) / eyeR);
    vec3 n = normalize(p);
    vec3 Vw = normalize(cameraPos.xyz - vWorldPos);
    vec3 Vb = qRotate(qConj(vSkinRot), normalize(transpose(mat3(uModel)) * Vw));
    vec3 Vl = normalize(qRotate(qConj(gaze), Vb));
    float rho = length(p.xy);
    float zPlane = sqrt(max(1.0 - irisR * irisR, 0.0));
    float limbus = p.z > 0.0 ? smoothstep(irisR - misc.x, irisR + misc.x, rho) : 1.0;

    // cornea: refract the view ray into the anterior chamber, hit the iris below the limbus plane
    vec2 uv = vec2(0.5);
    if (limbus < 1.0) {
        vec3 rd = refract(-Vl, n, 1.0 / irisP.z);
        if (rd.z > -1e-3) rd = -n;
        vec3 hit = p + rd * ((p.z - zPlane) / -rd.z);
        uv = hit.xy / (2.0 * irisR) + 0.5;
#ifdef FEATURE_EYE_POM
        // parallax occlusion: march below the plane until the ray passes the iris surface
        const int STEPS = 12;
        vec3 stepV = rd * (irisP.y / -rd.z) / float(STEPS);
        float prevDepth = 0.0, prevH = 1.0 - texture(uIrisHeight, uv).r;
        vec3 pos = hit;
        for (int s = 1; s <= STEPS; ++s) {
            vec3 np = pos + stepV;
            float depth = float(s) / float(STEPS);
            vec2 nuv = np.xy / (2.0 * irisR) + 0.5;
            float hDepth = 1.0 - texture(uIrisHeight, nuv).r;
            if (depth >= hDepth) {
                float a = (prevH - prevDepth) / max((prevH - prevDepth) - (hDepth - depth), 1e-5);
                uv = mix(pos.xy, np.xy, clamp(a, 0.0, 1.0)) / (2.0 * irisR) + 0.5;
                break;
            }
            pos = np;
            uv = nuv;
            prevDepth = depth;
            prevH = hDepth;
        }
#endif
    }
    vec4 ir = texture(uIrisAlbedo, uv);
    vec3 irisCol = mix(ir.rgb, vec3(0.75, 0.78, 0.72), misc.z * 0.85);   // zombie: milky
    vec3 scl = mix(sclera.rgb, vec3(0.70, 0.64, 0.45), misc.z * 0.4);
    scl *= 1.0 - 0.18 * pow(clamp(rho, 0.0, 1.0), 4.0) * step(0.0, p.z);  // darker toward the corners
    float sclMix = max(limbus, 1.0 - ir.a);
    vec3 baseCol = mix(irisCol, scl, sclMix);

    vec3 N = normalize(vNormal);                                     // cornea / sclera surface
    vec3 Ni = bindToWorld(qRotate(gaze, vec3(0.0, 0.0, 1.0)));       // iris plane
    vec3 Nd = normalize(mix(Ni, N, sclMix));
    float NdotV = max(dot(N, Vw), 1e-4);
    float f0c = pow((irisP.z - 1.0) / (irisP.z + 1.0), 2.0);
    float rc = max(irisP.w, 0.02);
    float ao = mix(1.0, vSurface.g * vSurface.g, misc.y);           // tearline / lid occlusion
    float transmit = 1.0 - (f0c + (1.0 - f0c) * pow(1.0 - NdotV, 5.0));

    vec3 diffuse = vec3(0.0), spec = vec3(0.0);
    for (int i = 0; i < lightCount.x; ++i) {
        vec3 L, Lc;
        lightAt(i, vWorldPos, L, Lc);
        diffuse += max(dot(Nd, L), 0.0) / PI * Lc;
        float NdotL = dot(N, L);
        if (NdotL > 0.0) { // clear wet coat over the whole eye
            vec3 H = normalize(Vw + L);
            float NdotH = max(dot(N, H), 0.0), VdotH = max(dot(Vw, H), 0.0);
            spec += F_Schlick(vec3(f0c), VdotH) * D_GGX(NdotH, rc) * V_SmithCorrelated(NdotV, NdotL, rc) * NdotL * Lc;
        }
    }
    diffuse = (diffuse + hemisphere(Nd)) * baseCol * transmit * ao;
    vec2 ab = envBrdf(NdotV, rc);
    spec = (spec + hemisphere(reflect(-Vw, N)) * (f0c * ab.x + ab.y)) * ao;
    oDiffuse = vec4(diffuse, 0.0);
    oSpecular = vec4(spec, 1.0);
    oNormal = vec4(N * 0.5 + 0.5, 1.0);
}
)GLSL";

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
