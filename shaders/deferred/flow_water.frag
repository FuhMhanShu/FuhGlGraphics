#version 330 core
// Water 2.0 flowing water: flow-mapped ripples (two cross-faded phases advected along the
// vertex velocity, stretched into streaks where the water is fast), screen-space reflection
// with the sky cubemap as fallback, refraction absorbed along the real water thickness
// (Beer-Lambert), foam from the vertex foam (rapids / plunge pool / curtain) broken up by
// advected foam cells, contact foam at thin water, soft banks. Manual depth test against
// the G-buffer depth (the post FBO has no depth attachment).
// Animation (water::FlowWaterAnimation): uFlowRate scales speed / ripples / foam; curtains
// are masked by their fall time (uCurtainFront / uCurtainTail, ragged edge, aerated leading
// edge) so a waterfall can start and stop. CPU twin of the mask: water::curtainCoverage().
in vec3 vWorldPos;
in vec3 vNormal;
in vec3 vVel;
in float vFoam;
in float vDepth;
in float vFallTime;
in float vAcross;
in float vEdge;      // curtains: 0 middle .. 1 side edge
uniform int uIsCurtain;
uniform float uFlowRate;
uniform float uCurtainFront;
uniform float uCurtainTail;
uniform float uFrontRagged;
uniform sampler2D uSceneHdr;   // unit 0: lit scene + planar water (refraction / SSR source)
uniform sampler2D uGDepth;     // unit 1: G-buffer depth
uniform samplerCube uSkyCube;  // unit 16
uniform int uUseSkyCube;
uniform vec3 uSkyTop;
uniform vec3 uSkyBottom;
uniform float uSkyScale;
uniform float uSunCos;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform vec3 uAmbient;
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform float uFoamLight;
uniform mat4 uViewProjPlain;
uniform mat4 uInvViewProj;
uniform vec3 uCamPos;
uniform vec2 uResolution;
uniform float uTime;
uniform vec3 uShallowColor;
uniform vec3 uDeepColor;
uniform vec3 uExtinction;
uniform vec3 uFoamColor;
uniform float uFresnelF0;
uniform float uReflectionStrength;
uniform float uRippleScale;
uniform float uNormalStrength;
uniform float uFlowCycle;
uniform float uSpeedScale;
uniform float uFoamStrength;
uniform float uEdgeFade;
uniform float uRefractionDistortion;
uniform float uGlintPower;
uniform int uSsrSteps;
out vec4 FragColor;

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
float vnoise(vec2 p) { // smooth value noise 0..1
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash12(i), b = hash12(i + vec2(1.0, 0.0));
    float c = hash12(i + vec2(0.0, 1.0)), d = hash12(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}
// Foam patches: domain-warped and with a rotated second octave, so the cells are round and
// organic instead of the axis-aligned blocks that plain value noise gives (visible where the
// flow axes stretch the coordinates, e.g. at a waterfall's brink).
float foamField(vec2 S, float o) {
    const mat2 R = mat2(0.80, -0.60, 0.60, 0.80);
    vec2 wp = S + (vec2(vnoise(S * 1.3 + 11.0 + o), vnoise(S * 1.3 - 7.0 + o)) - 0.5) * 1.1;
    return vnoise(wp * 2.7 + o) * 0.7 + vnoise(R * wp * 7.1 + 1.3 + o) * 0.3;
}
float rippleH(vec2 p) {
    return vnoise(p) * 0.55 + vnoise(p * 2.3 + 17.1) * 0.3 + vnoise(p * 5.1 - 3.7) * 0.15;
}
vec2 rippleGrad(vec2 p) {
    const float e = 0.06;
    return vec2(rippleH(p + vec2(e, 0.0)) - rippleH(p - vec2(e, 0.0)),
                rippleH(p + vec2(0.0, e)) - rippleH(p - vec2(0.0, e))) / (2.0 * e);
}
vec3 worldAt(vec2 uv, float depth) {
    vec4 w = uInvViewProj * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    return w.xyz / w.w;
}
vec3 skyColor(vec3 dir) {
    vec3 c = (uUseSkyCube == 1) ? texture(uSkyCube, dir).rgb : mix(uSkyBottom, uSkyTop, clamp(dir.y, 0.0, 1.0));
    return c * uSkyScale;
}

void main() {
    // --- curtain start / stop: only water between tail and front (in fall time) --------
    float lead = 0.0;
    if (uIsCurtain == 1) {
        float r = max(uFrontRagged, 1e-3);
        float tfn = vFallTime + (vnoise(vec2(vAcross * 1.3, uTime * 0.7)) - 0.5) * r * 1.6;
        float cov = 1.0 - smoothstep(uCurtainFront - r, uCurtainFront, tfn);
        if (uCurtainTail > 0.0) cov *= smoothstep(uCurtainTail, uCurtainTail + r, tfn);
        if (cov < 0.5) discard;
        lead = 1.0 - smoothstep(0.0, 0.35, uCurtainFront - vFallTime); // the leading edge is white
        if (uCurtainTail > 0.0) lead = max(lead, 1.0 - smoothstep(0.0, 0.25, vFallTime - uCurtainTail));
    }
    // frayed side edges: the sheet breaks up into ragged rivulets, more so lower down
    float sideFray = 1.0;
    if (uIsCurtain == 1) {
        float rag = vnoise(vec2(vFallTime * 2.6 + vAcross * 0.35, vAcross * 1.7)) * 0.6 +
                    vnoise(vec2(vFallTime * 7.0, vAcross * 4.3 + 9.1)) * 0.4;
        float cut = 1.0 - (0.10 + 0.24 * min(vFallTime * 1.4, 1.0)) * rag * 1.6;
        if (vEdge > cut) discard;
        sideFray = 1.0 - smoothstep(cut - 0.14, cut, vEdge);
    }
    float rate = clamp(uFlowRate, 0.0, 2.0);
    vec2 uv = gl_FragCoord.xy / uResolution;
    vec3 sceneCol = texture(uSceneHdr, uv).rgb;
    float sceneDepth = texture(uGDepth, uv).r;
    bool hasScene = sceneDepth < 0.99999;
    vec3 sceneWorld = worldAt(uv, sceneDepth);
    float dWater = length(vWorldPos - uCamPos);
    float dScene = hasScene ? length(sceneWorld - uCamPos) : 1e6;
    if (dScene < dWater - max(0.03, dWater * 0.002)) discard; // geometry in front of the water
    float thickness = hasScene ? max(dScene - dWater, 0.0) : 60.0; // along the view ray

    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 N0 = normalize(vNormal);
    if (dot(N0, V) < 0.0) N0 = -N0; // curtains are seen from both sides
    bool sheet = abs(N0.y) < 0.55;   // a steep waterfall sheet (thin, aerated)

    // --- flow-mapped ripples in the surface's tangent plane -----------------------------
    vec3 refAxis = abs(N0.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 T = normalize(cross(refAxis, N0));
    vec3 B = cross(N0, T);
    vec3 vel = vVel * uSpeedScale * rate;
    float speed = length(vel);
    vec2 P2 = vec2(dot(vWorldPos, T), dot(vWorldPos, B)) * uRippleScale;
    vec2 V2 = vec2(dot(vel, T), dot(vel, B)) * uRippleScale;
    vec2 dirF = length(V2) > 1e-4 ? normalize(V2) : vec2(1.0, 0.0);
    vec2 perpF = vec2(-dirF.y, dirF.x);
    float stretch = 1.0 + clamp(speed * 0.45, 0.0, 5.0); // fast water -> streaks
    float c = uFlowCycle;
    float f0 = fract(uTime / c), f1 = fract(uTime / c + 0.5);
    float w0 = 1.0 - abs(2.0 * f0 - 1.0), w1 = 1.0 - w0;
    vec2 Q0 = P2 - V2 * (f0 * c);
    vec2 Q1 = P2 - V2 * (f1 * c) + vec2(0.37, 0.71);
    vec2 S0 = vec2(dot(Q0, dirF) / stretch, dot(Q0, perpF));
    vec2 S1 = vec2(dot(Q1, dirF) / stretch, dot(Q1, perpF));
    vec2 gS = w0 * rippleGrad(S0) + w1 * rippleGrad(S1);
    vec2 g = dirF * (gS.x / stretch) + perpF * gS.y; // back from the flow frame
    float amp = uNormalStrength * (0.3 + min(speed, 6.0) * 0.17) / uRippleScale;
    vec3 N = normalize(N0 - (T * g.x + B * g.y) * amp * uRippleScale);

    // --- reflection: screen-space march, sky cubemap + sun as fallback ------------------
    float fres = uFresnelF0 + (1.0 - uFresnelF0) * pow(1.0 - max(dot(N, V), 0.0), 5.0);
    vec3 R = reflect(-V, N);
    vec3 refl = skyColor(R);
    refl += uSunColor * smoothstep(uSunCos, 1.0, dot(R, uSunDir));
    if (uSsrSteps > 0 && R.y > -0.2) {
        float t = 0.25;
        for (int i = 0; i < 64; ++i) {
            if (i >= uSsrSteps) break;
            vec3 P = vWorldPos + R * t;
            vec4 clip = uViewProjPlain * vec4(P, 1.0);
            if (clip.w <= 0.0) break;
            vec2 suv = clip.xy / clip.w * 0.5 + 0.5;
            if (any(lessThan(suv, vec2(0.0))) || any(greaterThan(suv, vec2(1.0)))) break;
            float sd = texture(uGDepth, suv).r;
            if (sd < 0.99999) {
                float dRay = length(P - uCamPos);
                float dHit = length(worldAt(suv, sd) - uCamPos);
                if (dRay > dHit + 0.02 && dRay < dHit + max(0.8, t * 0.3)) {
                    vec2 e = min(suv, 1.0 - suv);
                    float fade = smoothstep(0.0, 0.08, min(e.x, e.y)) * (1.0 - float(i) / float(uSsrSteps));
                    refl = mix(refl, texture(uSceneHdr, suv).rgb, fade);
                    break;
                }
            }
            t = t * 1.3 + 0.15;
        }
    }
    refl *= uReflectionStrength;

    // --- refraction, absorbed along the water path --------------------------------------
    float path = sheet ? vDepth * 2.0 : thickness;
    vec2 rOff = (N - N0).xz * uRefractionDistortion * clamp(thickness * 2.0, 0.0, 1.0) * 6.0;
    vec3 refr = texture(uSceneHdr, clamp(uv + rOff, vec2(0.001), vec2(0.999))).rgb;
    vec3 absorb = exp(-uExtinction * path * 2.0);
    vec3 body = mix(uShallowColor, uDeepColor, clamp(path * 0.3, 0.0, 1.0));
    vec3 refrCol = refr * absorb + body * (1.0 - absorb) * 0.8 * uFoamLight;
    vec3 col = mix(refrCol, refl, clamp(fres, 0.0, 1.0));
    col += uSunColor * pow(max(dot(R, uSunDir), 0.0), uGlintPower) * 1.5 * (1.0 - float(sheet) * 0.7);

    // --- foam / white water --------------------------------------------------------------
    float cells = w0 * foamField(S0, 0.0) + w1 * foamField(S1, 5.3);
    float contact = hasScene ? (1.0 - smoothstep(0.0, 0.35, thickness)) * smoothstep(0.4, 2.5, speed) * 0.7 : 0.0;
    float fa = clamp(max(max(vFoam * min(rate, 1.4), contact), lead) * uFoamStrength, 0.0, 1.0);
    float sheetA = 1.0;
    cells = clamp((cells - 0.5) * 1.8 + 0.5, 0.0, 1.0); // more contrast: patches, not a white blanket
    float th = 1.0 - fa * 0.75;
    float foam = fa > 0.001 ? smoothstep(th - 0.22, th + 0.22, cells + 0.05 * fa) : 0.0;
    vec3 skyAmb = (uSkyTop + uSkyBottom) * 0.5 * uSkyScale + uAmbient;
    vec3 foamRad = uFoamColor * (uSunColor * 0.07 * max(dot(N0, uSunDir), 0.25) + skyAmb * 0.7) * uFoamLight;
    if (!sheet) {
        col = mix(col, foamRad, foam * 0.92);
    } else {
        // A falling sheet = many rivulets stretched along the fall. Glassy and see-through
        // at the lip, then more and more aerated: white streaks with torn gaps that show
        // the dark rock behind. Three bands of streaks (coarse ribs, mid, fine), the
        // lateral coordinate wanders with the fall so nothing is ruler-straight.
        float wobL = vnoise(vec2(S0.x * 0.35, S0.y * 0.6)) - 0.5;
        float wobL1 = vnoise(vec2(S1.x * 0.35 + 4.0, S1.y * 0.6)) - 0.5;
        float wob = (w0 * wobL + w1 * wobL1) * 0.9;
        vec2 A0 = vec2(S0.x * 0.20, S0.y * 2.2 + wob), A1 = vec2(S1.x * 0.20, S1.y * 2.2 + wob + 7.7);
        float coarse = w0 * vnoise(A0 * vec2(1.0, 0.45)) + w1 * vnoise(A1 * vec2(1.0, 0.45) + 2.0);
        float mid = w0 * vnoise(A0) + w1 * vnoise(A1);
        float fine = w0 * vnoise(A0 * vec2(1.6, 3.1) + 3.1) + w1 * vnoise(A1 * vec2(1.6, 3.1) - 1.9);
        float st = 0.35 * coarse + 0.40 * mid + 0.25 * fine;
        st = clamp((st - 0.5) * 1.9 + 0.5, 0.0, 1.0); // the averaged bands are flat: add contrast
        float aer = clamp(max(vFoam * min(rate, 1.4), lead), 0.0, 1.0);
        // water mass: dense at the lip, increasingly torn lower down
        float dens = smoothstep(0.22 + 0.08 * aer, 0.52, st + 0.30 * (1.0 - aer));
        float white = smoothstep(0.66 - 0.20 * aer, 0.92 - 0.14 * aer, st + 0.14 * cells);
        vec3 glass = mix(col, refr * 0.6 + body * 0.35 * uFoamLight, 0.45);
        // the sheet is lit from within and shows a faint rim where it is seen edge-on
        float rim = pow(1.0 - clamp(abs(dot(N0, V)), 0.0, 1.0), 2.0);
        vec3 shade = mix(vec3(0.62, 0.72, 0.80), vec3(1.0), white); // thin water is grey-blue, only dense water is white
        col = mix(glass, foamRad * shade * (0.70 + 0.42 * st) + rim * skyAmb * 0.25, clamp(white + 0.35 * dens * aer, 0.0, 1.0));
        sheetA = clamp(0.88 * dens * (0.50 + 0.50 * aer) + 0.14 * white, 0.0, 1.0) * sideFray;
        sheetA *= smoothstep(0.0, 0.10, vFallTime) * 0.6 + 0.4; // fade in right at the lip
    }

    // fog, then the soft bank edge
    if (uFogDensity > 0.0) col = mix(col, uFogColor, 1.0 - exp(-uFogDensity * dWater));
    float edge = hasScene ? smoothstep(0.0, uEdgeFade, thickness) : 1.0;
    if (sheet) edge = sheetA;
    FragColor = vec4(mix(sceneCol, col, edge), 1.0);
}
