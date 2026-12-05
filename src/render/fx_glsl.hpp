#pragma once

/// @file fx_glsl.hpp
/// @brief GLSL of the G44 fire volume + heat-haze passes and the G45 glass pass. The math
/// mirrors the pure CPU twins in render/fire.hpp and render/glass.hpp.

namespace fuhglgraphics::render {

// --- shared: hash + 3D value noise + fbm (GLSL) --------------------------------------
#define FUHGL_FX_NOISE                                                                     \
    "float fxHash(vec3 p) {\n"                                                             \
    "    p = fract(p * vec3(443.897, 441.423, 437.195));\n"                                \
    "    p += dot(p, p.yzx + 19.19);\n"                                                    \
    "    return fract((p.x + p.y) * p.z);\n"                                               \
    "}\n"                                                                                  \
    "float fxNoise(vec3 p) {\n"                                                            \
    "    vec3 i = floor(p); vec3 f = fract(p); vec3 u = f * f * (3.0 - 2.0 * f);\n"        \
    "    float a = fxHash(i), b = fxHash(i + vec3(1,0,0)), c = fxHash(i + vec3(0,1,0));\n" \
    "    float d = fxHash(i + vec3(1,1,0)), e = fxHash(i + vec3(0,0,1));\n"                \
    "    float f1 = fxHash(i + vec3(1,0,1)), g = fxHash(i + vec3(0,1,1));\n"               \
    "    float h = fxHash(i + vec3(1,1,1));\n"                                             \
    "    return mix(mix(mix(a, b, u.x), mix(c, d, u.x), u.y),\n"                           \
    "               mix(mix(e, f1, u.x), mix(g, h, u.x), u.y), u.z);\n"                    \
    "}\n"                                                                                  \
    "float fxFbm(vec3 p) {\n"                                                              \
    "    float v = 0.0, a = 0.5;\n"                                                        \
    "    for (int i = 0; i < 4; ++i) { v += a * fxNoise(p); p = p * 2.07 + vec3(5.1, 1.3, 7.7); a *= 0.5; }\n" \
    "    return v / 0.9375;\n"                                                             \
    "}\n"

// --- G44 volumetric fire: fullscreen raymarch of the temperature field of up to 4 fires,
// emission = blackbody(T) (LUT from render::blackbodyRgb/blackbodyLuminance) * density,
// cooled soot above the flames absorbs. Depth-tested along the ray against gDepth.
constexpr const char* kFireFrag =
    "#version 330 core\n"
    "in vec2 vUV;\n"
    "uniform sampler2D uHdr;   // unit 0\n"
    "uniform sampler2D uGDepth; // unit 1\n"
    "uniform mat4 uInvViewProj;\n"
    "uniform vec3 uCamPos;\n"
    "uniform int uFireCount;\n"
    "uniform vec4 uFirePos[4]; // xyz = base, w = radius\n"
    "uniform vec4 uFireA[4];   // height, temperature, ambient, intensity\n"
    "uniform vec4 uFireB[4];   // turbulence, soot, time, seed\n"
    "uniform vec3 uBBColor[32]; // blackbody rgb (luminance 1), 500 K .. 2600 K\n"
    "uniform float uBBLum[32];  // relative luminance (1 at 1500 K)\n"
    "uniform float uFrame;\n"
    "out vec4 FragColor;\n" FUHGL_FX_NOISE
    "vec3 blackbody(float T) {\n"
    "    float x = clamp((T - 500.0) / 2100.0, 0.0, 1.0) * 31.0;\n"
    "    int i = int(floor(x)); int j = min(i + 1, 31); float f = x - float(i);\n"
    "    return mix(uBBColor[i] * uBBLum[i], uBBColor[j] * uBBLum[j], f);\n"
    "}\n"
    "bool boxHit(vec3 ro, vec3 rd, vec3 bmin, vec3 bmax, out float t0, out float t1) {\n"
    "    vec3 inv = 1.0 / rd;\n"
    "    vec3 ta = (bmin - ro) * inv, tb = (bmax - ro) * inv;\n"
    "    vec3 lo = min(ta, tb), hi = max(ta, tb);\n"
    "    t0 = max(max(lo.x, lo.y), max(lo.z, 0.0));\n"
    "    t1 = min(min(hi.x, hi.y), hi.z);\n"
    "    return t1 > t0;\n"
    "}\n"
    "void main() {\n"
    "    vec3 base = texture(uHdr, vUV).rgb;\n"
    "    float d = texture(uGDepth, vUV).r;\n"
    "    vec4 wp = uInvViewProj * vec4(vUV * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);\n"
    "    vec3 scenePos = wp.xyz / wp.w;\n"
    "    vec4 fp = uInvViewProj * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);\n"
    "    vec3 rd = normalize(fp.xyz / fp.w - uCamPos);\n"
    "    float tScene = d < 0.99999 ? length(scenePos - uCamPos) : 1e6;\n"
    "    vec3 L = vec3(0.0); float trans = 1.0;\n"
    "    float jitter = fxHash(vec3(gl_FragCoord.xy, uFrame));\n"
    "    for (int k = 0; k < 4; ++k) {\n"
    "        if (k >= uFireCount) break;\n"
    "        vec3 P = uFirePos[k].xyz; float R = uFirePos[k].w;\n"
    "        float H = uFireA[k].x, Tmax = uFireA[k].y, Tamb = uFireA[k].z, I = uFireA[k].w;\n"
    "        float turb = uFireB[k].x, soot = uFireB[k].y, t = uFireB[k].z, seed = uFireB[k].w;\n"
    "        vec3 ext = vec3(R * 1.6, H * 1.45, R * 1.6);\n"
    "        float t0, t1;\n"
    "        if (!boxHit(uCamPos, rd, P - vec3(ext.x, 0.02 * H, ext.z), P + ext, t0, t1)) continue;\n"
    "        t1 = min(t1, tScene);\n"
    "        if (t1 <= t0) continue;\n"
    "        const int STEPS = 48;\n"
    "        float ds = (t1 - t0) / float(STEPS);\n"
    "        float tt = t0 + ds * jitter;\n"
    "        for (int s = 0; s < STEPS; ++s, tt += ds) {\n"
    "            vec3 q = uCamPos + rd * tt - P;\n"
    "            float y = q.y / H;\n"
    "            if (y < 0.0 || y > 1.45) continue;\n"
    "            // campfire = several flame tongues rising from the fuel bed (each a swaying\n"
    "            // teardrop with its own height/phase) eroded by upward-advected turbulence\n"
    "            float rise = t * (2.0 + 2.0 * y);\n"
    "            vec3 nq = q / max(R, 1e-3) * vec3(2.6, 1.1, 2.6) + vec3(seed * 3.1, -rise, seed * 1.7);\n"
    "            vec3 warp = vec3(fxNoise(nq * 0.7), 0.0, fxNoise(nq * 0.7 + 13.0)) - vec3(0.5, 0.0, 0.5);\n"
    "            float n = fxFbm(nq + warp * 1.5);\n"
    "            float field = -4.0;\n"
    "            for (int j = 0; j < 6; ++j) {\n"
    "                float fj = float(j) + seed * 7.0;\n"
    "                float ang = fj * 2.399;\n"
    "                float rad = (j == 0) ? 0.0 : R * (0.35 + 0.25 * fxHash(vec3(fj, 1.0, 2.0)));\n"
    "                vec2 c = vec2(cos(ang), sin(ang)) * rad;\n"
    "                float hj = H * ((j == 0) ? 1.0 : 0.5 + 0.35 * fxHash(vec3(fj, 5.0, 1.0)))\n"
    "                         * (0.85 + 0.15 * sin(t * (5.0 + fj) + fj));\n"
    "                float yj = q.y / hj;\n"
    "                if (yj > 1.2) continue;\n"
    "                vec2 sway = vec2(sin(t * 3.1 + fj * 1.7 + q.y * 4.0 / H), cos(t * 2.7 + fj + q.y * 3.0 / H))\n"
    "                          * R * 0.22 * turb * yj * yj;\n"
    "                float wj = R * ((j == 0) ? 0.75 : 0.45) * pow(max(1.0 - yj, 0.0), 0.7);\n"
    "                vec2 d2 = q.xz - c - sway;\n"
    "                float fl = 1.0 - dot(d2, d2) / max(wj * wj, 1e-6);\n"
    "                field = max(field, fl);\n"
    "            }\n"
    "            float hraw = field * (1.0 - 0.35 * y) + (n - 0.55) * 0.9 * turb;\n"
    "            float heat = clamp(hraw, 0.0, 1.0);\n"
"            float dens = smoothstep(0.04, 0.22, heat);\n"
    "            // luminous soot glows from ~950 K (visible flame edge) up to the core temperature\n"
    "            float T = mix(1000.0, Tmax, pow(heat, 0.6));\n"
    "            // blue premixed zone at the very base (CH* emission), tiny\n"
    "            float blue = smoothstep(0.1, 0.0, y) * smoothstep(0.3, 0.8, heat) * 0.2;\n"
    "            vec3 em = blackbody(T) * dens + vec3(0.15, 0.3, 1.0) * blue;\n"
    "            L += trans * em * (I * 3.2 * ds / max(R, 0.05));\n"
    "            // cooled soot above the luminous tips absorbs (dark wisps, only inside the plume)\n"
    "            float rr = length(q.xz) / R;\n"
    "            float plume = exp(-rr * rr * 1.2) * smoothstep(1.55, 0.9, rr) * smoothstep(1.45, 1.05, y);\n"
    "            float smoke = soot * smoothstep(0.6, 1.2, y) * plume * smoothstep(-0.6, -0.1, hraw) * (1.0 - dens) * (0.4 + n);\n"
    "            trans *= exp(-smoke * 3.0 * ds / max(R, 0.05));\n"
"        }\n"
    "    }\n"
    "    FragColor = vec4(base * trans + L, 1.0);\n"
    "}\n";

// --- G44 heat haze: refraction by the turbulent hot plume above every fire. The gradient
// of n(T) = 1 + 2.93e-4 * 288.15 / T perpendicular to the ray is integrated along the
// ray; the background is looked up at the deflected direction (angle -> uv with the
// camera's tan(fov/2)), weighted by the distance between plume sample and background.
constexpr const char* kHazeFrag =
    "#version 330 core\n"
    "in vec2 vUV;\n"
    "uniform sampler2D uHdr;   // unit 0\n"
    "uniform sampler2D uGDepth; // unit 1\n"
    "uniform mat4 uInvViewProj;\n"
    "uniform vec3 uCamPos;\n"
    "uniform vec3 uCamRight;\n"
    "uniform vec3 uCamUp;\n"
    "uniform float uTanHalfFov;\n"
    "uniform float uAspect;\n"
    "uniform int uFireCount;\n"
    "uniform vec4 uFirePos[4]; // xyz = base, w = radius\n"
    "uniform vec4 uFireA[4];   // height, temperature, ambient, plumeHeight\n"
    "uniform vec4 uFireB[4];   // hazeStrength, eddyScale, time, seed\n"
    "uniform float uFrame;\n"
    "out vec4 FragColor;\n" FUHGL_FX_NOISE
    "float plumeExcess(float dT, float H, float z) {\n"
    "    if (z < 0.0) return 0.0;\n"
    "    if (z <= H) return dT * (1.0 - 0.45 * z / H);\n"
    "    float zv = 0.6 * H;\n"
    "    return dT * 0.55 * pow(zv / (zv + (z - H)), 5.0 / 3.0);\n"
    "}\n"
    "float plumeRad(float R, float H, float z) {\n"
    "    return z <= H ? R * (1.0 - 0.55 * clamp(z / H, 0.0, 1.0)) : R * 0.45 + 0.12 * (z - H);\n"
    "}\n"
    "float nAir(float T) { return 1.0 + 2.93e-4 * 288.15 / max(T, 1.0); }\n"
    "float tempAt(vec3 q, int k) {\n"
    "    float R = uFirePos[k].w, H = uFireA[k].x, Tmax = uFireA[k].y, Tamb = uFireA[k].z;\n"
    "    float eddy = uFireB[k].y, t = uFireB[k].z, seed = uFireB[k].w;\n"
    "    float b = plumeRad(R, H, q.y);\n"
    "    float mean = plumeExcess(Tmax - Tamb, H, q.y) * exp(-dot(q.xz, q.xz) / (b * b));\n"
    "    // intermittent turbulent mixing: hot gas pockets and entrained cold air are separated\n"
    "    // by thin interfaces (ridged noise -> sharp temperature jumps, fluctuation ~ the mean\n"
    "    // excess), eddies rise with the plume (~2 m/s) and grow with height\n"
    "    float sc = eddy * (1.0 + 0.8 * max(q.y - H, 0.0));\n"
    "    vec3 nq = q / sc + vec3(seed * 13.7, -t * 2.0 / sc, seed * 5.3);\n"
    "    float n1 = 1.0 - abs(2.0 * fxNoise(nq) - 1.0);\n"
    "    float n2 = 1.0 - abs(2.0 * fxNoise(nq * 2.3 + 7.0) - 1.0);\n"
    "    float n = n1 * 0.65 + n2 * 0.35;\n"
    "    return Tamb + mean * max(0.0, 1.0 + 1.6 * (n * n - 0.4));\n"
    "}\n"
    "bool boxHit(vec3 ro, vec3 rd, vec3 bmin, vec3 bmax, out float t0, out float t1) {\n"
    "    vec3 inv = 1.0 / rd;\n"
    "    vec3 ta = (bmin - ro) * inv, tb = (bmax - ro) * inv;\n"
    "    vec3 lo = min(ta, tb), hi = max(ta, tb);\n"
    "    t0 = max(max(lo.x, lo.y), max(lo.z, 0.0));\n"
    "    t1 = min(min(hi.x, hi.y), hi.z);\n"
    "    return t1 > t0;\n"
    "}\n"
    "void main() {\n"
    "    float d = texture(uGDepth, vUV).r;\n"
    "    vec4 wp = uInvViewProj * vec4(vUV * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);\n"
    "    vec3 scenePos = wp.xyz / wp.w;\n"
    "    vec4 fp = uInvViewProj * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);\n"
    "    vec3 rd = normalize(fp.xyz / fp.w - uCamPos);\n"
    "    float tScene = d < 0.99999 ? length(scenePos - uCamPos) : 60.0;\n"
    "    vec2 ang = vec2(0.0);\n"
    
    "    for (int k = 0; k < 4; ++k) {\n"
    "        if (k >= uFireCount) break;\n"
    "        vec3 P = uFirePos[k].xyz; float R = uFirePos[k].w, H = uFireA[k].x, PH = uFireA[k].w;\n"
    "        float bTop = plumeRad(R, H, H + PH) * 1.7;\n"
    "        float t0, t1;\n"
    "        if (!boxHit(uCamPos, rd, P - vec3(bTop, 0.0, bTop), P + vec3(bTop, H + PH, bTop), t0, t1)) continue;\n"
    "        t1 = min(t1, tScene);\n"
    "        if (t1 <= t0) continue;\n"
    "        const int STEPS = 48;\n"
    "        float ds = (t1 - t0) / float(STEPS);\n"
    "        float tt = t0 + ds * 0.5; // no per-pixel jitter: neighbouring rays must see the same field\n"
    "        float h = 0.2 * uFireB[k].y;\n"
    "        vec2 a = vec2(0.0);\n"
    "        for (int s = 0; s < STEPS; ++s, tt += ds) {\n"
    "            vec3 q = uCamPos + rd * tt - P;\n"
    "            float n0 = nAir(tempAt(q, k));\n"
    "            float gr = (nAir(tempAt(q + uCamRight * h, k)) - n0) / h;\n"
    "            float gu = (nAir(tempAt(q + uCamUp * h, k)) - n0) / h;\n"
    "            // apparent shift of the background seen through this slab of air\n"
    "            float lever = clamp((tScene - tt) / tScene, 0.0, 1.0);\n"
    "            a += vec2(gr, gu) * (ds / n0) * lever;\n"
    "        }\n"
    "        ang += a * uFireB[k].x;\n"
    "    }\n"
    "    vec2 off = vec2(ang.x / (2.0 * uTanHalfFov * uAspect), ang.y / (2.0 * uTanHalfFov));\n"
    "    vec2 uv2 = clamp(vUV + off, vec2(0.001), vec2(0.999));\n"
    "    // keep foreground objects in front of the plume sharp: only displace into pixels\n"
    "    // that are themselves behind the plume\n"
    "    float d2 = texture(uGDepth, uv2).r;\n"
    "    if (d2 < d - 0.002) uv2 = vUV;\n"
    "    FragColor = vec4(texture(uHdr, uv2).rgb, 1.0);\n"
    "}\n";

// --- G45 glass: forward mesh pass over the lit HDR image ------------------------------
constexpr const char* kGlassVert = R"GLSL(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
uniform mat4 uModel;
uniform mat3 uNormalMat;
uniform mat4 uViewProj;
out vec3 vWorldPos;
out vec3 vNormal;
void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = normalize(uNormalMat * aNormal);
    gl_Position = uViewProj * wp;
}
)GLSL";

constexpr const char* kGlassFrag = R"GLSL(#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;
uniform sampler2D uSceneHdr;   // unit 0: opaque lit scene (refraction source)
uniform sampler2D uGDepth;     // unit 1
uniform samplerCube uSkyCube;  // unit 16
uniform int uUseSkyCube;
uniform vec3 uSkyTop;
uniform vec3 uSkyBottom;
uniform vec3 uAmbient;         // ambient light reflected by frosted glass
uniform mat4 uViewProj;        // jittered (depth test, same as the G-buffer)
uniform mat4 uViewProjPlain;   // un-jittered (re-projection of refracted rays)
uniform mat4 uInvViewProj;
uniform vec3 uCamPos;
uniform vec2 uResolution;
uniform vec3 uIor;             // per-channel IOR (R 650, G 550, B 450 nm)
uniform int uSolid;
uniform float uThickness;
uniform vec3 uCenter;          // object center (solid bodies: back-surface normal estimate)
uniform vec3 uSigma;           // Beer-Lambert absorption coefficients 1/m
uniform float uRoughness;
uniform vec3 uTint;
uniform vec3 uEmissive;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform int uLightCount;
uniform vec3 uLightPos[8];
uniform vec3 uLightCol[8];     // color * intensity
// P4: clustered light lists (same textures / layout as the lighting pass, see deferred_glsl.hpp)
uniform int uClustered;        // 1 = point/spot lights of this pixel's cluster instead of the first 8
uniform sampler2D uClLights;
uniform sampler2D uClTable;
uniform sampler2D uClIndex;
uniform int uClNx;
uniform int uClTilePx;
uniform int uClSlices;
uniform int uClGlobalCount;
uniform float uClZNear;
uniform float uClLogRatio;
uniform vec4 uClViewZ;
out vec4 FragColor;

float fresnelDielectric(float cosI, float eta) {
    cosI = clamp(abs(cosI), 0.0, 1.0);
    float sinT2 = (1.0 - cosI * cosI) / (eta * eta);
    if (sinT2 >= 1.0) return 1.0;
    float cosT = sqrt(1.0 - sinT2);
    float rs = (cosI - eta * cosT) / (cosI + eta * cosT);
    float rp = (eta * cosI - cosT) / (eta * cosI + cosT);
    return 0.5 * (rs * rs + rp * rp);
}
vec2 project(vec3 p) {
    vec4 c = uViewProjPlain * vec4(p, 1.0);
    return c.xy / max(c.w, 1e-5) * 0.5 + 0.5;
}
float ggx(float NdotH, float a) {
    float a2 = a * a;
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / (3.14159265 * d * d);
}
void main() {
    vec2 uv = gl_FragCoord.xy / uResolution;
    float sceneDepth = texture(uGDepth, uv).r;
    bool hasScene = sceneDepth < 0.99999;
    vec4 swp = uInvViewProj * vec4(uv * 2.0 - 1.0, sceneDepth * 2.0 - 1.0, 1.0);
    vec3 sceneWorld = swp.xyz / swp.w;
    vec4 gc = uViewProj * vec4(vWorldPos, 1.0);
    float gDepthTex = gc.z / max(gc.w, 1e-6) * 0.5 + 0.5;
    if (hasScene && gDepthTex > sceneDepth + 0.00005) discard; // opaque geometry in front
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 N = normalize(vNormal);
    // culling by the interpolated normal (independent of the mesh winding): only the
    // surface facing the camera is shaded, the far side is accounted for by the path length
    if (dot(N, V) < -0.02) discard;
    if (dot(N, V) < 0.0) N = normalize(N + V * (0.01 - dot(N, V)));
    float cosI = max(dot(N, V), 1e-3);
    float dGlass = length(vWorldPos - uCamPos);
    float behind = hasScene ? max(length(sceneWorld - uCamPos) - dGlass, 0.0) : 40.0;
    // --- transmission per wavelength band (dispersion) ---
    vec3 trans;
    float pathLen = 0.0;
    float blurR = uRoughness * 0.045;
    for (int c = 0; c < 3; ++c) {
        float ior = uIor[c];
        vec3 T = refract(-V, N, 1.0 / ior);
        float cosT = max(dot(T, -N), 0.05);
        float inside;
        vec3 dirOut;
        if (uSolid == 1) {
            // solid convex body: chord through a sphere of diameter uThickness around the
            // object center (exact for balls, a good estimate for convex blobs), then the
            // second refraction at the back surface (normal from the center) -> real lens
            // imaging: a crystal ball shows the scene behind it upside down
            float chord = 2.0 * dot(uCenter - vWorldPos, T);
            inside = clamp(chord, 0.002, uThickness * 1.2);
            vec3 exitP0 = vWorldPos + T * inside;
            vec3 Nb = normalize(exitP0 - uCenter);
            dirOut = refract(T, -Nb, ior);
            if (dot(dirOut, dirOut) < 1e-6) dirOut = reflect(T, -Nb); // total internal reflection
        } else {
            inside = uThickness * 2.0 / cosT; // thin shell: front + back wall
            dirOut = -V;                      // flat panes exit parallel to the entry ray
        }
        pathLen += inside / 3.0;
        vec3 exitP = vWorldPos + T * inside;
        vec2 suv = clamp(project(exitP + dirOut * behind), vec2(0.001), vec2(0.999));
        float acc = 0.0, w = 0.0;
        // frosted glass: disk blur of the transmitted image
        for (int i = 0; i < 8; ++i) {
            float a = float(i) * 2.39996 + 0.7;
            float r = sqrt((float(i) + 0.5) / 8.0) * blurR;
            vec2 o = vec2(cos(a), sin(a)) * r * vec2(uResolution.y / uResolution.x, 1.0);
            acc += texture(uSceneHdr, clamp(suv + o, vec2(0.001), vec2(0.999)))[c];
            w += 1.0;
            if (uRoughness < 0.01) break;
        }
        trans[c] = acc / w;
    }
    vec3 absorb = exp(-uSigma * pathLen);
    // --- reflection: sky + screen-space lookup of the lit scene ---
    vec3 R = reflect(-V, N);
    vec3 env = (uUseSkyCube == 1) ? texture(uSkyCube, R).rgb : mix(uSkyBottom, uSkyTop, clamp(R.y * 0.5 + 0.5, 0.0, 1.0));
    env = mix(env, uAmbient, clamp(uRoughness * 2.0, 0.0, 1.0));
    vec2 ruv = project(vWorldPos + R * 1.5);
    if (all(greaterThan(ruv, vec2(0.02))) && all(lessThan(ruv, vec2(0.98)))) {
        float edge = min(min(ruv.x, 1.0 - ruv.x), min(ruv.y, 1.0 - ruv.y));
        env = mix(env, texture(uSceneHdr, ruv).rgb, smoothstep(0.02, 0.12, edge) * 0.8);
    }
    float F = fresnelDielectric(cosI, uIor.g);
    // --- specular highlights of sun + point lights (GGX) ---
    float a = max(uRoughness * uRoughness, 0.0025);
    vec3 spec = vec3(0.0);
    {
        vec3 H = normalize(uSunDir + V);
        float NdotL = max(dot(N, uSunDir), 0.0);
        spec += uSunColor * ggx(max(dot(N, H), 0.0), a) * fresnelDielectric(max(dot(H, V), 0.0), uIor.g) * NdotL * 0.25;
    }
    if (uClustered == 1) {
        float depth = max(-dot(uClViewZ, vec4(vWorldPos, 1.0)), 0.0);
        int slice = 0;
        if (depth > uClZNear) slice = min(uClSlices - 1, int(log(depth / uClZNear) / uClLogRatio * float(uClSlices)));
        ivec2 tile = ivec2(gl_FragCoord.xy) / uClTilePx;
        vec4 tb = texelFetch(uClTable, ivec2(tile.x + tile.y * uClNx, slice), 0);
        int offset = int(tb.x + 0.5);
        int total = uClGlobalCount + int(tb.y + 0.5);
        for (int k = 0; k < total; ++k) {
            int e = k < uClGlobalCount ? k : offset + (k - uClGlobalCount);
            int tx = e >> 2;
            vec4 ent = texelFetch(uClIndex, ivec2(tx & 1023, tx >> 10), 0);
            int li = int(ent[e & 3] + 0.5);
            vec4 pI = texelFetch(uClLights, ivec2(0, li), 0);
            vec4 col = texelFetch(uClLights, ivec2(1, li), 0);
            vec4 dT = texelFetch(uClLights, ivec2(2, li), 0);
            vec4 p0 = texelFetch(uClLights, ivec2(3, li), 0);
            vec4 p1 = texelFetch(uClLights, ivec2(4, li), 0);
            int t = int(dT.w + 0.5);
            if (t == 1) continue; // directional: the sun term above covers it
            vec3 Lv = pI.xyz - vWorldPos;
            float dist = length(Lv);
            vec3 L = Lv / max(dist, 1e-4);
            float att = pI.w / max(p0.x + p0.y * dist + p0.z * dist * dist, 1e-5);
            if (p0.w > 0.0) att *= clamp(1.0 - pow(clamp(dist / p0.w, 0.0, 1.0), 4.0), 0.0, 1.0);
            if (t == 2) att *= smoothstep(p1.y, p1.x, dot(-L, normalize(dT.xyz)));
            vec3 H = normalize(L + V);
            float NdotL = max(dot(N, L), 0.0);
            spec += col.rgb * att * ggx(max(dot(N, H), 0.0), a) * fresnelDielectric(max(dot(H, V), 0.0), uIor.g) * NdotL * 0.25;
        }
    } else
    for (int i = 0; i < 8; ++i) {
        if (i >= uLightCount) break;
        vec3 Lv = uLightPos[i] - vWorldPos;
        float dist = length(Lv);
        vec3 L = Lv / max(dist, 1e-4);
        vec3 H = normalize(L + V);
        float NdotL = max(dot(N, L), 0.0);
        float att = 1.0 / (1.0 + 0.35 * dist + 0.12 * dist * dist);
        spec += uLightCol[i] * att * ggx(max(dot(N, H), 0.0), a) * fresnelDielectric(max(dot(H, V), 0.0), uIor.g) * NdotL * 0.25;
    }
    spec = min(spec, vec3(60.0));
    vec3 col = trans * absorb * (1.0 - F) + env * F * uTint + spec * uTint + uEmissive;
    FragColor = vec4(col, 1.0);
}
)GLSL";

} // namespace fuhglgraphics::render
