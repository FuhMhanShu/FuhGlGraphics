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
out vec2 vUV;
out vec4 vColor;
out float vLifeFrac;
out float vSeed;
void main() {
    vLifeFrac = clamp(aVelLife.w / max(aMaxLife.x, 1e-4), 0.0, 1.0);
    vSeed = aMaxLife.y;
    if (aVelLife.w <= 0.0) { // dead particle -> degenerate, clipped
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        vUV = aCorner; vColor = vec4(0.0);
        return;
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
        float halfLen = max(speed * uStreak * 0.5, aPosSize.w);
        vec3 worldS = aPosSize.xyz + side * (aCorner.x * aPosSize.w * 0.5) + axis * (aCorner.y * halfLen);
        gl_Position = uViewProj * vec4(worldS, 1.0);
        vUV = aCorner;
        vColor = aColorAlpha;
        // drops right in front of the lens are out of focus: fade them out
        vColor.a *= smoothstep(1.5, 4.5, length(camPos - aPosSize.xyz));
        return;
    }
    float stretch = (uFlame == 1) ? 1.55 : 1.0; // flames are taller than wide
    vec3 world = aPosSize.xyz + (right * aCorner.x + up * (aCorner.y * stretch)) * aPosSize.w;
    gl_Position = uViewProj * vec4(world, 1.0);
    vUV = aCorner;
    vColor = aColorAlpha;
}
