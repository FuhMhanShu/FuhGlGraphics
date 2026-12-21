#version 330 core
in vec2 vUV;
in vec4 vColor;
in float vLifeFrac;
in float vSeed;
#ifndef FUH_PARTICLE_FORWARD
uniform sampler2D uSceneDepth; // unit set by beginPass (the G-buffer depth)
uniform vec2 uViewport;        // internal render resolution
uniform float uCsZNear, uCsZFar;
#endif
uniform int uBlendMode;        // 0 = additive (premultiplied), 1 = alpha
uniform int uFlame;            // G35: 1 = teardrop flame shading instead of a soft round sprite
uniform float uTime;           // G35: simulation time, scrolls the flame turbulence upward
uniform float uStreak;         // G38: > 0 = rain streak shading (thin, fading ends)
uniform float uTemperature;    // G44: > 0 = blackbody coloring (K)
uniform vec3 uBBColor[16];     // G44: blackbody LUT 500 K .. 2600 K (luminance-normalized)
uniform float uBBLum[16];      // G44: relative luminance (1 at 1500 K)
out vec4 FragColor;
vec3 blackbody(float T) {
    float x = clamp((T - 500.0) / 2100.0, 0.0, 1.0) * 15.0;
    int i = int(floor(x)); int j = min(i + 1, 15); float f = x - float(i);
    return mix(uBBColor[i] * uBBLum[i], uBBColor[j] * uBBLum[j], f);
}
#ifndef FUH_PARTICLE_FORWARD
float linearize(float d) {
    return 2.0 * uCsZNear * uCsZFar / max(uCsZFar + uCsZNear - (2.0 * d - 1.0) * (uCsZFar - uCsZNear), 1e-6);
}
#endif
// --- G35 flame helpers: deterministic 2D value noise + 3-octave fbm -------------------
float hash21(vec2 p) {
    p = fract(p * vec2(234.34, 435.345));
    p += dot(p, p + 34.23);
    return fract(p.x * p.y);
}
float vnoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}
float fbm2(vec2 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 3; ++i) {
        v += a * vnoise(p);
        p = p * 2.03 + vec2(17.3, 9.1);
        a *= 0.5;
    }
    return v;
}
void main() {
    float lifeFade = smoothstep(0.0, 0.1, vLifeFrac) * smoothstep(1.0, 0.6, vLifeFrac);
#ifdef FUH_PARTICLE_FORWARD
    // Forward already has a depth attachment. Do not sample it (which would
    // create a feedback loop); hardware testing occludes these fragments.
    float depthFade = 1.0;
#else
    // soft particles: fade when geometry is close in front of the billboard
    float sceneD = linearize(texture(uSceneDepth, gl_FragCoord.xy / uViewport).r);
    float partD = linearize(gl_FragCoord.z);
    float depthFade = clamp((sceneD - partD) / 0.3, 0.0, 1.0);
#endif
    if (uFlame == 1) {
        // G35 flame: teardrop mask in billboard space, vUV.y = -1 base .. +1 tip
        float yy = vUV.y * 0.5 + 0.5;              // 0 at the base .. 1 at the tip
        float w = mix(1.0, 0.16, yy);              // teardrop width profile
        float xx = vUV.x / max(w, 0.05);
        // turbulence: noise scrolls upward with time, seeded per particle
        float n = fbm2(vec2(xx * 2.8 + vSeed * 7.13, yy * 2.4 - uTime * 2.6 + vSeed * 3.7));
        // teardrop as an ellipse in normalized flame space: rounded base, pointed tip at yy ~ 0.94
        float cy = 0.32, ry = 0.62;
        float body = length(vec2(xx, (yy - cy) / ry));
        float shape = smoothstep(1.0, 0.25, body + (n - 0.5) * 0.8);
        // heat: hottest in the core near the base, flickering tongues higher up
        float heat = clamp(1.38 - yy * 1.2 + (n - 0.5) * 0.5, 0.0, 1.0);
        vec3 col;
        if (uTemperature > 0.0) {
            // G44: heat ramp -> temperature -> Planck color/brightness (1 at 1500 K)
            col = blackbody(mix(700.0, uTemperature, heat)) * max(max(vColor.r, vColor.g), vColor.b);
        } else {
            col = mix(vec3(0.30, 0.03, 0.0), vec3(1.0, 0.10, 0.0), smoothstep(0.0, 0.28, heat));
            col = mix(col, vec3(1.0, 0.45, 0.06), smoothstep(0.28, 0.62, heat));
            col = mix(col, vec3(1.0, 0.92, 0.70), smoothstep(0.62, 0.92, heat));
            col *= mix(vec3(1.0), vColor.rgb, 0.4);   // emitter tint
        }
        float a = shape * vColor.a * lifeFade * depthFade;
        if (a <= 0.001) discard;
        if (uBlendMode == 0) FragColor = vec4(col * a, a); // premultiplied additive
        else FragColor = vec4(col * (0.8 + 0.2 * n), a);
        return;
    }
    // G44: glowing embers cool down over their life (Planck color + brightness)
    vec3 baseCol = vColor.rgb;
    if (uTemperature > 0.0) {
        float T = uTemperature * (0.45 + 0.55 * pow(vLifeFrac, 0.7));
        float flick = 0.75 + 0.25 * sin(uTime * 23.0 + vSeed * 0.37);
        baseCol = blackbody(T) * max(max(vColor.r, vColor.g), vColor.b) * flick;
    }
    if (uStreak > 0.0) {
        // streak: soft across, fading toward both ends (motion blur)
        float across = 1.0 - abs(vUV.x);
        float along = 1.0 - vUV.y * vUV.y;
        float a = vColor.a * across * along * lifeFade * depthFade;
        if (a <= 0.001) discard;
        if (uBlendMode == 0) FragColor = vec4(baseCol * a, a);
        else FragColor = vec4(baseCol, a);
        return;
    }
    float r = length(vUV);
    if (r > 1.0) discard;
    float soft = smoothstep(1.0, 0.15, r);                 // radial falloff
    float a = vColor.a * soft * lifeFade * depthFade;
    if (a <= 0.001) discard;
    if (uBlendMode == 0) FragColor = vec4(baseCol * a, a); // premultiplied additive
    else FragColor = vec4(baseCol, a);
}
