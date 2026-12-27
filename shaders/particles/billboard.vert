#version 330 core
layout(location = 0) in vec2 aCorner;     // quad corner in [-1,1]^2
layout(location = 4) in vec4 aPosSize;    // xyz = world pos, w = current size
layout(location = 5) in vec4 aVelLife;    // xyz = velocity, w = remaining life
layout(location = 6) in vec4 aColorAlpha; // rgb = color, a = alpha
layout(location = 7) in vec4 aMaxLife;    // x = max life, y = per-particle seed
uniform mat4 uViewProj;
uniform mat4 uInvView; // camera view inverse: rotation part gives the billboard axes
uniform int uFlame;    // G35: 1 = stretch the billboard vertically (flame teardrop in the FS)
uniform float uStreak; // G38: > 0 = velocity-aligned streak, length = |vel| * uStreak (rain)
// Shared by forward/deferred and CPU/compute instance data. Keep the legacy
// simulation unchanged, and apply optional size, alpha and RGB factors at draw time.
// 16 keys matches ParticleLifetimeCurve::maxKeys and ParticleColorCurve::maxKeys.
uniform int uSizeOverLifeCount;
uniform vec2 uSizeOverLife[16]; // x = normalized age, y = size factor
uniform int uAlphaOverLifeCount;
uniform vec2 uAlphaOverLife[16]; // x = normalized age, y = alpha factor
uniform int uColorOverLifeCount;
uniform vec4 uColorOverLife[16]; // x = normalized age, yzw = RGB factors
out vec2 vUV;
out vec4 vColor;
flat out vec3 vColorFactor;
out float vLifeFrac;
out float vSeed;
float sampleLifetimeCurve(float age, int count, vec2 keys[16]) {
    if (count == 0) return 1.0;
    vec2 previous = keys[0];
    for (int i = 1; i < 16; ++i) {
        if (i >= count) break;
        vec2 next = keys[i];
        if (age <= next.x) {
            float span = next.x - previous.x;
            // Guard against a driver flushing a very tiny interval to zero.
            if (span <= 0.0) return next.y;
            return mix(previous.y, next.y, clamp((age - previous.x) / span, 0.0, 1.0));
        }
        previous = next;
    }
    return previous.y;
}
vec3 sampleColorCurve(float age) {
    if (uColorOverLifeCount == 0) return vec3(1.0);
    vec4 previous = uColorOverLife[0];
    for (int i = 1; i < 16; ++i) {
        if (i >= uColorOverLifeCount) break;
        vec4 next = uColorOverLife[i];
        if (age <= next.x) {
            float span = next.x - previous.x;
            if (span <= 0.0) return next.yzw;
            return mix(previous.yzw, next.yzw, clamp((age - previous.x) / span, 0.0, 1.0));
        }
        previous = next;
    }
    return previous.yzw;
}
void main() {
    vLifeFrac = clamp(aVelLife.w / max(aMaxLife.x, 1e-4), 0.0, 1.0);
    vSeed = aMaxLife.y;
    vColorFactor = vec3(1.0);
    if (aVelLife.w <= 0.0) { // dead particle -> degenerate, clipped
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        vUV = aCorner; vColor = vec4(0.0);
        return;
    }
    float size = aPosSize.w;
    vColor = aColorAlpha;
    if (uSizeOverLifeCount > 0 || uAlphaOverLifeCount > 0 || uColorOverLifeCount > 0) {
        // Use the particle's actual max lifetime, not the legacy fade floor.
        float age = clamp(1.0 - aVelLife.w / aMaxLife.x, 0.0, 1.0);
        float sizeFactor = sampleLifetimeCurve(age, uSizeOverLifeCount, uSizeOverLife);
        float alphaFactor = sampleLifetimeCurve(age, uAlphaOverLifeCount, uAlphaOverLife);
        if (sizeFactor <= 0.0 || alphaFactor <= 0.0) {
            // Clip the whole billboard, including streaks and costly clouds.
            // This changes no live slot, counter, lifetime or integration.
            gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
            vUV = aCorner; vColor = vec4(0.0);
            return;
        }
        size *= sizeFactor;
        // The shared fragment paths retain their existing life/depth fades,
        // shading, thermal colour and blend functions.
        vColor.a *= alphaFactor;
        // Keep birth tint/thermal inputs unchanged; multiply final shaded RGB in the FS.
        vColorFactor = sampleColorCurve(age);
    }
    vec3 right = vec3(uInvView[0].xyz);
    vec3 up = vec3(uInvView[1].xyz);
    if (uStreak > 0.0) {
        // motion-blurred rain streak: long axis = velocity (exposure time uStreak), short axis
        // perpendicular to it and to the view direction, width = size
        vec3 v = aVelLife.xyz;
        float speed = length(v);
        vec3 axis = speed > 1e-4 ? v / speed : vec3(0.0, -1.0, 0.0);
        vec3 camPos = vec3(uInvView[3].xyz);
        vec3 toCam = normalize(camPos - aPosSize.xyz);
        vec3 side = cross(axis, toCam);
        float sl = length(side);
        side = sl > 1e-4 ? side / sl : right;
        float halfLen = max(speed * uStreak * 0.5, size);
        vec3 worldS = aPosSize.xyz + side * (aCorner.x * size * 0.5) + axis * (aCorner.y * halfLen);
        gl_Position = uViewProj * vec4(worldS, 1.0);
        vUV = aCorner;
        // drops right in front of the lens are out of focus: fade them out
        vColor.a *= smoothstep(1.5, 4.5, length(camPos - aPosSize.xyz));
        return;
    }
    float stretch = (uFlame == 1) ? 1.55 : 1.0; // flames are taller than wide
    vec3 world = aPosSize.xyz + (right * aCorner.x + up * (aCorner.y * stretch)) * size;
    gl_Position = uViewProj * vec4(world, 1.0);
    vUV = aCorner;
}
