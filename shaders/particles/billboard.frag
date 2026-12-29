#version 330 core
in vec2 vUV;
in vec4 vColor;
flat in vec3 vColorFactor;
in float vLifeFrac;
in float vSeed;
#ifndef FUH_PARTICLE_FORWARD
uniform sampler2D uSceneDepth; // unit set by beginPass (the G-buffer depth)
uniform vec2 uViewport;        // internal render resolution
uniform float uCsZNear, uCsZFar;
#endif
#ifdef FUH_PARTICLE_TEXTURE
uniform sampler2D uSpriteTexture; // normalized billboard UV, not scene depth
#endif
uniform int uBlendMode;        // 0 = additive (premultiplied), 1 = alpha
uniform int uFlame;            // G35: 1 = teardrop flame shading instead of a soft round sprite
uniform float uTime;           // G35: simulation time, scrolls the flame turbulence upward
uniform float uStreak;         // G38: > 0 = rain streak shading (thin, fading ends)
uniform float uTemperature;    // G44: > 0 = blackbody coloring (K)
uniform vec3 uBBColor[16];     // G44: blackbody LUT 500 K .. 2600 K (luminance-normalized)
uniform float uBBLum[16];      // G44: relative luminance (1 at 1500 K)
uniform float uVolume;         // > 0 = every billboard is a small cloud: its density
uniform float uHeat;           // glow of that cloud at birth, cools to smoke over its life
uniform vec3 uCloudToLight;    // toward the light, in billboard space (right, up, to the camera)
uniform vec3 uCloudLight;      // colour of that light
uniform float uCloudGlow;      // strength of the glow, against the exposure of the picture
uniform vec3 uCloudAmbient;    // light from everywhere else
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
// --- small clouds: 3D value noise, marched front to back through a sphere -----------------
#ifdef FUH_PARTICLE_FORWARD
const int kCloudSteps = 4;     // the standard picture also runs on a Raspberry Pi
const int kCloudOctaves = 2;
#else
const int kCloudSteps = 8;
const int kCloudOctaves = 3;
#endif
float vnoise3(vec3 p) { // two slices of the 2D noise, blended
    float z = floor(p.z), f = fract(p.z);
    f = f * f * (3.0 - 2.0 * f);
    return mix(vnoise(p.xy + z * vec2(37.1, 17.7)), vnoise(p.xy + (z + 1.0) * vec2(37.1, 17.7)), f);
}
vec2 cloudDensity(vec3 p, vec3 drift) { // x = density, y = the noise itself, about -1 .. 1
    float n = 0.0, a = 0.55, all = 0.0;
    vec3 q = p * 1.6 + drift;
    for (int i = 0; i < kCloudOctaves; ++i) {
        n += a * vnoise3(q);
        all += a;
        q = q * 2.07 + vec3(11.3, 5.7, 3.1);
        a *= 0.5;
    }
    n = clamp((n / all - 0.5) * 3.2, -1.0, 1.0);
    return vec2(clamp((1.0 - length(p)) * 2.6 - 0.75 + n * 1.5, 0.0, 1.0), n); // billows eat into the sphere
}
vec3 fireColour(float t) { // 0 = dark red .. 1 = nearly white
    vec3 c = mix(vec3(0.0), vec3(0.9, 0.10, 0.01), smoothstep(0.05, 0.30, t));
    c = mix(c, vec3(2.2, 0.72, 0.09), smoothstep(0.25, 0.60, t));
    return mix(c, vec3(3.4, 2.5, 1.2), smoothstep(0.60, 1.0, t));
}
vec4 smallCloud(float age) {
    float r2 = dot(vUV, vUV);
    if (r2 >= 1.0) return vec4(0.0);
    float half_ = sqrt(1.0 - r2), stepLen = 2.0 * half_ / float(kCloudSteps);
    vec3 own = fract(vec3(vSeed) * vec3(0.6180, 0.7548, 0.5698)) * 23.0; // small numbers: the hash loses its digits in large ones
    vec3 drift = own + vec3(0.0, -uTime * 0.35, age * 0.9);
    float heat = uHeat * exp(-4.2 * age), seen = 1.0;
    vec3 light = vec3(0.0);
    for (int i = 0; i < kCloudSteps; ++i) {
        vec3 p = vec3(vUV, half_ - (float(i) + 0.5) * stepLen);
        vec2 cloud = cloudDensity(p, drift);
        float d = cloud.x;
        if (d <= 0.01) continue;
#ifdef FUH_PARTICLE_FORWARD
        float shade = clamp(0.55 + 0.75 * dot(p, uCloudToLight), 0.0, 1.0) * (1.0 - 0.45 * d);
#else
        float shade = exp(-2.6 * cloudDensity(p + uCloudToLight * 0.34, drift).x) * clamp(0.65 + 0.6 * dot(p, uCloudToLight), 0.0, 1.2);
#endif
        float part = 1.0 - exp(-uVolume * d * stepLen);
        // Hottest where it is dense and deep; the smoke in front of it hides the glow bit by bit.
        float t = heat * (1.0 - 0.45 * length(p)) * (0.72 + 0.62 * cloud.y);
        vec3 c = vColor.rgb * (uCloudAmbient + uCloudLight * shade) + fireColour(clamp(t, 0.0, 1.0)) * uCloudGlow;
        light += seen * part * c;
        seen *= 1.0 - part;
    }
    float a = 1.0 - seen;
    return a <= 0.001 ? vec4(0.0) : vec4(light / a, a);
}
void main() {
    // Standard straight RGBA modulation, before additive premultiplication.
    // The untextured variants have no additional active sampler (WebGL feedback).
#ifdef FUH_PARTICLE_TEXTURE
    vec4 sprite = texture(uSpriteTexture, vUV * 0.5 + 0.5);
#else
    vec4 sprite = vec4(1.0);
#endif
    float lifeFade = smoothstep(0.0, 0.1, vLifeFrac) * smoothstep(1.0, 0.6, vLifeFrac);
#ifdef FUH_PARTICLE_FORWARD
    // Forward already has a depth attachment. Do not sample it (which would
    // create a feedback loop); hardware testing occludes these fragments.
    float depthFade = 1.0;
#else
    // soft particles: fade when geometry is close in front of the billboard
    float sceneD = linearize(texture(uSceneDepth, gl_FragCoord.xy / uViewport).r);
    float partD = linearize(gl_FragCoord.z);
    float depthFade = clamp((sceneD - partD) / (uVolume > 0.0 ? 0.9 : 0.3), 0.0, 1.0);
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
        col *= vColorFactor * sprite.rgb;
        float a = shape * vColor.a * lifeFade * depthFade * sprite.a;
        if (a <= 0.001) discard;
        if (uBlendMode == 0) FragColor = vec4(col * a, a); // premultiplied additive
        else FragColor = vec4(col * (0.8 + 0.2 * n), a);
        return;
    }
    if (uVolume > 0.0) {
        lifeFade = smoothstep(0.0, 0.35, vLifeFrac) * smoothstep(1.0, 0.95, vLifeFrac); // there at once, dissolves slowly
        vec4 cloud = smallCloud(1.0 - vLifeFrac);
        cloud.rgb *= vColorFactor * sprite.rgb;
        float a = cloud.a * vColor.a * lifeFade * depthFade * sprite.a;
        if (a <= 0.001) discard;
        if (uBlendMode == 0) FragColor = vec4(cloud.rgb * a, a);
        else FragColor = vec4(cloud.rgb, a);
        return;
    }
    // G44: glowing embers cool down over their life (Planck color + brightness)
    vec3 baseCol = vColor.rgb;
    if (uTemperature > 0.0) {
        float T = uTemperature * (0.45 + 0.55 * pow(vLifeFrac, 0.7));
        float flick = 0.75 + 0.25 * sin(uTime * 23.0 + vSeed * 0.37);
        baseCol = blackbody(T) * max(max(vColor.r, vColor.g), vColor.b) * flick;
    }
    baseCol *= vColorFactor * sprite.rgb;
    if (uStreak > 0.0) {
        // streak: soft across, fading toward both ends (motion blur)
        float across = 1.0 - abs(vUV.x);
        float along = 1.0 - vUV.y * vUV.y;
        float a = vColor.a * across * along * lifeFade * depthFade * sprite.a;
        if (a <= 0.001) discard;
        if (uBlendMode == 0) FragColor = vec4(baseCol * a, a);
        else FragColor = vec4(baseCol, a);
        return;
    }
    float r = length(vUV);
    if (r > 1.0) discard;
    float soft = smoothstep(1.0, 0.15, r);                 // radial falloff
    float a = vColor.a * soft * lifeFade * depthFade * sprite.a;
    if (a <= 0.001) discard;
    if (uBlendMode == 0) FragColor = vec4(baseCol * a, a); // premultiplied additive
    else FragColor = vec4(baseCol, a);
}
