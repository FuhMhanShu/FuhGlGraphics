#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;
in float vCrest;
in vec2 vLocalXZ;
in float vJacobian;
in float vCrestRms;
uniform sampler2D uSceneHdr; // unit 0: lighting output without the water (refraction)
uniform sampler2D uGDepth;   // unit 1: G-buffer depth (occlusion + shore foam)
uniform sampler2D uReflTex;  // unit 2: planar reflection target
uniform samplerCube uSkyCube; // unit kTextureUnitSkyCube (16): sharp sky mirror on top
uniform int uUseSkyCube;
uniform vec3 uSkyTop;
uniform vec3 uSkyBottom;
uniform float uSunCos;
uniform mat4 uInvViewProj;
uniform mat4 uViewProj;      // camera viewProj (un-jittered): water fragment -> depth value
uniform vec3 uCamPos;
uniform vec2 uResolution;    // internal resolution in pixels
uniform float uTime;
uniform vec3 uPlaneN;        // world water-plane normal (for the depth below the surface)
uniform vec3 uDeepColor;
uniform vec3 uShallowColor;
uniform vec3 uFoamColor;
uniform float uFresnelF0;
uniform float uReflectionStrength;
uniform float uDistortion;
uniform float uRefractionDistortion;
uniform float uFoamCrestStart;
uniform float uFoamCrestSoftness;
uniform float uShoreFoamWidth;
uniform float uFoamStrength;
uniform float uGlintPower;
uniform float uDetailScale;
uniform float uWhitecap;        // G43: whitecap coverage 0..1 (sea state)
uniform float uBottomlessDepth; // G43: depth where nothing is below (open sea), 0 = legacy
uniform float uDetailFade;      // G43: ripple fade distance (0 = off)
uniform float uFoamJStart;      // G43: Jacobian below which breaking foam starts
uniform float uSssStrength;     // G43: crest light transmission
uniform vec3 uSssColor;
uniform vec3 uPointPos[4];      // G43: nearest point lights (fire light on a lake at night)
uniform vec3 uPointCol[4];
uniform int uPointCount;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform float uSkyScale;  // weather: static sky reflection scale (night / clouds)
uniform float uFoamLight; // light on the foam (1 = full day)
out vec4 FragColor;
// procedural ripple heightfield (two scrolling directional sines + one diagonal)
float rippleH(vec2 p, float t) {
    return sin(p.x * 2.1 + t * 1.1) * sin(p.y * 1.7 - t * 0.9) * 0.6
         + sin(dot(p, vec2(4.3, 3.1)) - t * 1.9) * 0.4
         + sin(dot(p, vec2(-7.7, 5.9)) + t * 2.6) * 0.25;
}
void main() {
    vec2 uv = gl_FragCoord.xy / uResolution;
    // manual depth test: the post-pass FBO has no depth attachment, so the water fragment's
    // own depth value (projected with the camera viewProj) is compared against the G-buffer
    // depth -- both live in the same depth-texture quantization
    float sceneDepth = texture(uGDepth, uv).r;
    bool hasScene = sceneDepth < 0.99999;
    vec4 swp = uInvViewProj * vec4(uv * 2.0 - 1.0, sceneDepth * 2.0 - 1.0, 1.0);
    vec3 sceneWorld = swp.xyz / swp.w;
    vec4 waterClip = uViewProj * vec4(vWorldPos, 1.0);
    float waterDepthTex = waterClip.z / max(waterClip.w, 1e-6) * 0.5 + 0.5;
    if (hasScene && waterDepthTex > sceneDepth + 0.0002) discard; // scene in front of the water
    // the fixed tolerance above lives in non-linear depth: far away (hundreds of units) it
    // spans meters, so shore land just above the water line passed the test and got painted
    // with full shore foam (white land). Second test in linear world distance with a small
    // relative epsilon: scene geometry clearly in front of the water fragment occludes it.
    if (hasScene) {
        float dScene = length(sceneWorld - uCamPos);
        float dWater = length(vWorldPos - uCamPos);
        if (dScene < dWater - max(0.03, dWater * 0.002)) discard;
    }
    // detail ripple normal on top of the Gerstner wave normal
    vec2 p = vLocalXZ * uDetailScale;
    float e = 0.35;
    float t = uTime;
    float hx = rippleH(p + vec2(e, 0.0), t) - rippleH(p - vec2(e, 0.0), t);
    float hz = rippleH(p + vec2(0.0, e), t) - rippleH(p - vec2(0.0, e), t);
    vec3 detailN = normalize(vec3(-hx / (2.0 * e), 1.0, -hz / (2.0 * e)));
    // G43: fade the procedural ripples with distance (they alias into moire stripes far out)
    float rippleFade = uDetailFade > 0.0 ? exp(-length(vWorldPos - uCamPos) / uDetailFade) : 1.0;
    vec3 N = normalize(vec3(vNormal.xz + detailN.xz * 0.6 * rippleFade, vNormal.y));
    vec3 V = normalize(uCamPos - vWorldPos);
    // water depth below this fragment (scene point under the surface) for shore foam + absorption
    // no geometry below (open sea): the ray never reaches a bottom -> deep water (G43 fix:
    // before, the refraction showed the sky through an "infinitely shallow" sea)
    float waterDepth = hasScene ? max(-dot(sceneWorld - vWorldPos, uPlaneN), 0.0) : uBottomlessDepth;
    // smoothstep needs edge0 < edge1: foam fades in as the water gets shallower
    float shoreFoam = hasScene ? (1.0 - smoothstep(0.0, uShoreFoamWidth, waterDepth)) : 0.0;
    float crestFoam = smoothstep(uFoamCrestStart, uFoamCrestStart + uFoamCrestSoftness, vCrest);
    // G43 whitecaps: where the Gerstner field folds (Jacobian -> 0) the crest breaks; broken
    // up by two octaves of procedural foam cells so it reads as streaky spume, not a band
    float jFoam = 0.0;
    if (uWhitecap > 0.0) {
        float cells = rippleH(vLocalXZ * 1.7, uTime * 0.6) * 0.5 + rippleH(vLocalXZ * 4.3 + 7.1, uTime) * 0.35;
        jFoam = smoothstep(uFoamJStart, uFoamJStart - 0.35, vJacobian + cells * 0.25)
              * clamp(uWhitecap * 12.0, 0.0, 1.0); // amount follows the breaking fraction
        jFoam *= smoothstep(-0.2, 0.6, vCrestRms); // only on the upper part of the waves
        crestFoam *= smoothstep(0.0, 0.6, cells + 0.5);
    }
    float foam = clamp(max(max(shoreFoam, crestFoam), jFoam) * uFoamStrength, 0.0, 1.0);
    // fresnel (dielectric)
    float fres = uFresnelF0 + (1.0 - uFresnelF0) * pow(1.0 - max(dot(N, V), 0.0), 5.0);
    vec3 R = reflect(-V, N);
    // surface reflection: planar reflection (mirrored camera shares the projection, so the
    // screen uv maps 1:1, only distorted by the wave normal) ...
    vec2 reflUV = clamp(uv + N.xz * uDistortion, vec2(0.001), vec2(0.999));
    vec4 planar = texture(uReflTex, reflUV);
    // ... plus a sharp sky mirror sampled by the reflected ray (the planar target is
    // half-res and distorted, the cubemap gives the crisp sky/sun reflection on top)
    // the static (daytime) sky is scaled like the IBL (weather: night / clouds -> darker)
    vec3 skyRefl = ((uUseSkyCube == 1) ? texture(uSkyCube, R).rgb
                                       : mix(uSkyBottom, uSkyTop, clamp(R.y, 0.0, 1.0))) * uSkyScale;
    skyRefl += uSunColor * smoothstep(uSunCos, 1.0, dot(R, uSunDir));
    // Water 2.0: the planar target holds the mirrored geometry (alpha 1) over the sky (alpha 0);
    // where it shows open sky the sharp cubemap along the wave-bent ray takes over (before,
    // the sky was added on top of the planar sky: a washed-out, grey lake)
    vec3 refl = mix(skyRefl, planar.rgb, clamp(planar.a, 0.0, 1.0)) * uReflectionStrength;
    // refraction: scene HDR distorted by the normal, absorbed with depth, tinted by the body color
    vec2 refrUV = clamp(uv + N.xz * uRefractionDistortion, vec2(0.001), vec2(0.999));
    vec3 refr = texture(uSceneHdr, refrUV).rgb;
    vec3 absorb = exp(-vec3(1.8, 0.60, 0.40) * waterDepth);
    vec3 body = mix(uShallowColor, uDeepColor, clamp(waterDepth * 0.25, 0.0, 1.0));
    // the in-scattered body color is lit by the sky/sun (it glowed unlit at night before)
    vec3 refrCol = refr * absorb + body * (1.0 - absorb) * 0.8 * uFoamLight;
    vec3 col = mix(refrCol, refl, clamp(fres, 0.0, 1.0));
    // sun glint on the wave normals
    col += uSunColor * pow(max(dot(R, uSunDir), 0.0), uGlintPower) * 2.0;
    // G43 crest subsurface transmission: the sun shines through thin, raised wave crests
    // seen against the light (the green-turquoise glow of a breaking wave)
    float crestThin = smoothstep(0.2, 1.4, vCrestRms);
    float backLit = pow(clamp(dot(-V, uSunDir) * 0.5 + 0.5, 0.0, 1.0), 4.0);
    float sunUp = clamp(uSunDir.y * 3.0, 0.0, 1.0);
    col += uSssColor * uSunColor * (uSssStrength * crestThin * backLit * sunUp * 0.04)
           * (1.0 - clamp(fres, 0.0, 1.0));
    // G43 point-light glitter (a campfire or lantern reflected on the wavelets)
    for (int i = 0; i < 4; ++i) {
        if (i >= uPointCount) break;
        vec3 Lv = uPointPos[i] - vWorldPos;
        float dist = length(Lv);
        vec3 L = Lv / max(dist, 1e-3);
        vec3 H = normalize(L + V);
        float spec = pow(max(dot(N, H), 0.0), uGlintPower * 0.25) * fres;
        col += uPointCol[i] * spec / (1.0 + 0.35 * dist + 0.12 * dist * dist);
    }
    // foam on top ("Gicht" at the crests + shore foam)
    col = mix(col, uFoamColor * uFoamLight, foam); // foam is lit, not emissive (dark at night)
    // distance fog
    if (uFogDensity > 0.0)
        col = mix(col, uFogColor, 1.0 - exp(-uFogDensity * length(vWorldPos - uCamPos)));
    FragColor = vec4(col, 1.0);
}
