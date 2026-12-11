#version 330 core
in vec2 vUV;
uniform sampler2D uHdr; // unit 0: upscaled HDR
uniform sampler2D uGDepth; // unit 1: G-buffer depth (internal resolution) for ray occlusion
uniform float uExposure;
uniform int uUseTonemap;
uniform int uOperator; // G23: 0 = ACES, 1 = Reinhard, 2 = Uncharted2, 3 = linear, 4 = AgX (see render/tonemap.hpp)
// P1 camera post (render/camera_exposure.hpp)
uniform sampler2D uExposureTex; // unit 2: 1x1 "exposure" target, .r = adapted log2 avg luminance
uniform int uAutoExposure;      // 1 = multiply the exposure by key / avg (clamped)
uniform float uAeKeyLog;        // log2(key)
uniform float uAeMinEv;
uniform float uAeMaxEv;
uniform float uVignette;        // 0 = off
uniform float uAspect;          // output width / height
uniform float uGrain;           // 0 = off (display-space amplitude)
uniform uint uFrame;            // grain seed
uniform vec2 uSunScreen;    // sun position in uv of the output image
uniform float uRayStrength; // 0 = god rays off
uniform float uRayDecay;
uniform int uRaySamples;
out vec4 FragColor;
vec3 aces(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }
// G23: Uncharted 2 (Hable) filmic curve, white point 11.2 -- CPU twin: tonemapUncharted2()
vec3 uncharted2(vec3 x) {
    const float A = 0.15, B = 0.50, C = 0.10, D = 0.20, E = 0.02, F = 0.30, W = 11.2;
    vec3 cur = ((x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F)) - vec3(E / F);
    vec3 white = ((vec3(W) * (A * W + C * B) + D * E) / (vec3(W) * (A * W + B) + D * F)) - vec3(E / F);
    return clamp(cur / white, 0.0, 1.0);
}
// P1 AgX (Wrensch fit) -- CPU twin: tonemapAgx() in render/tonemap.hpp
vec3 agxContrast(vec3 x) {
    vec3 x2 = x * x, x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}
vec3 agx(vec3 c) {
    const mat3 inset = mat3(0.842479062253094, 0.0423282422610123, 0.0423756549057051,
                            0.0784335999999992, 0.878468636469772, 0.0784336,
                            0.0792237451477643, 0.0791661274605434, 0.879142973793104);
    const mat3 outset = mat3(1.19687900512017, -0.0528968517574562, -0.0529716355144438,
                             -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
                             -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
    const float minEv = -12.47393, maxEv = 4.026069;
    vec3 v = inset * max(c, vec3(0.0));
    v = clamp(log2(max(v, vec3(1e-10))), minEv, maxEv);
    v = agxContrast((v - minEv) / (maxEv - minEv));
    v = outset * v;
    return clamp(pow(max(v, vec3(0.0)), vec3(2.2)), 0.0, 1.0);
}
// P1 integer hash for the film grain (stable per pixel + frame)
float hash3(uvec3 v) {
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    return float(v.x & 0xFFFFu) / 65535.0;
}
vec3 tonemapOp(vec3 c, int op) {
    if (op == 4) return agx(c);                      // AgX
    if (op == 1) return c / (c + vec3(1.0));        // Reinhard
    if (op == 2) return uncharted2(c);               // Uncharted2
    if (op == 3) return clamp(c, 0.0, 1.0);          // linear
    return aces(c);                                  // 0 = ACES (default)
}
void main() {
    float exposure = uExposure;
    if (uAutoExposure == 1) {
        // CPU twin: autoExposureFactor() in render/camera_exposure.hpp
        float avgLog = texelFetch(uExposureTex, ivec2(0, 0), 0).r;
        exposure *= exp2(clamp(uAeKeyLog - avgLog, uAeMinEv, uAeMaxEv));
    }
    vec3 c = texture(uHdr, vUV).rgb * exposure;
    if (uVignette > 0.0) {
        // CPU twin: vignetteFactor() in render/camera_exposure.hpp (lens falloff, in HDR)
        vec2 d = (vUV - 0.5) * vec2(uAspect, 1.0);
        float r2 = dot(d, d) / (0.25 * uAspect * uAspect + 0.25);
        c *= max(1.0 - uVignette * r2 * r2 * (3.0 - 2.0 * r2), 0.0);
    }
    if (uRayStrength > 0.0) {
        // god rays: weighted average of the HDR image along the segment from this pixel
        // toward the sun's screen position. Each sample is occluded when the G-buffer depth
        // at its uv is closer than the ray line (sun ~ far plane), so geometry (trees,
        // hills) casts real light shafts.
        float depthP = texture(uGDepth, vUV).r;
        vec2 delta = (uSunScreen - vUV) / max(float(uRaySamples), 1.0);
        vec3 acc = vec3(0.0);
        vec2 suv = vUV;
        for (int i = 0; i < 64; ++i) {
            if (i >= uRaySamples) break;
            suv += delta;
            float t = float(i + 1) / max(float(uRaySamples), 1.0);
            float rayDepth = mix(depthP, 1.0, t);
            float sceneDepth = texture(uGDepth, clamp(suv, vec2(0.001), vec2(0.999))).r;
            float occl = step(rayDepth - 0.002, sceneDepth); // 1 = light passes, 0 = blocked
            vec3 s = texture(uHdr, clamp(suv, vec2(0.001), vec2(0.999))).rgb;
            // weight 1 at the sun end, decaying toward the pixel: shafts come from the
            // bright sky/sun region, modulated per-pixel by the geometry occlusion
            float d = pow(uRayDecay, float(uRaySamples - i));
            acc += max(s - vec3(0.35), vec3(0.0)) * d * occl;
        }
        c += (acc / max(float(uRaySamples), 1.0)) * uRayStrength;
    }
    if (uUseTonemap == 1) {
        c = tonemapOp(c, uOperator); // G23: operator selectable per frame
        c = pow(c, vec3(1.0 / 2.2));
    } else {
        c = clamp(c, 0.0, 1.0);
    }
    if (uGrain > 0.0) {
        // film grain in display space, strongest in the mid tones (less in black/white)
        float n = hash3(uvec3(uvec2(gl_FragCoord.xy), uFrame)) - 0.5;
        float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
        c = clamp(c + n * uGrain * (0.35 + 2.6 * l * (1.0 - l)), 0.0, 1.0);
    }
    FragColor = vec4(c, 1.0);
}
