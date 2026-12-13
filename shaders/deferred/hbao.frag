#version 330 core
in vec2 vUV;
uniform sampler2D uGNormal; // unit 0
uniform sampler2D uGDepth;  // unit 1
uniform mat4 uInvViewProj;  // non-jittered camera viewProj inverse (world reconstruction)
uniform mat4 uViewProj;     // non-jittered camera viewProj (march sample projection)
uniform int uHbaoEnabled;
uniform float uRadius;      // world-space march radius
uniform float uBias;        // height-above-plane bias in world units (self-occlusion)
uniform int uDirs;          // tangent directions (clamped 1..16)
uniform int uSteps;         // march steps per direction (clamped 1..8)
uniform float uPower;       // final exponent
uniform float uRotSeed;     // per-frame direction rotation
out vec4 FragColor;
void main() {
    if (uHbaoEnabled != 1) { FragColor = vec4(1.0); return; }
    float depth = texture(uGDepth, vUV).r;
    if (depth >= 0.99999) { FragColor = vec4(1.0); return; } // sky: no AO
    vec4 wp = uInvViewProj * vec4(vUV * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    vec3 P = wp.xyz / wp.w;                                     // world position
    vec3 N = normalize(texture(uGNormal, vUV).rgb * 2.0 - 1.0);  // world normal
    vec3 up = abs(N.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 T = normalize(cross(up, N));
    vec3 B = cross(N, T);
    float rot = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233)) + uRotSeed) * 43758.5453) * 6.2831853;
    float cr = cos(rot), sr = sin(rot);
    int dirs = clamp(uDirs, 1, 16);
    int steps = clamp(uSteps, 1, 8);
    // visibility = MEAN over the directions (each direction is one slice of the hemisphere).
    // (Multiplying them, as before, sent every pixel that sees geometry on most sides - a
    // room, a corner - towards black: 8 directions at 0.7 gave 0.06.)
    float vis = 0.0;
    float rad = max(uRadius, 1e-5);
    for (int d = 0; d < 16; ++d) {
        if (d >= dirs) break;
        float phi = 6.2831853 * float(d) / float(dirs);
        vec2 dir2 = vec2(cos(phi) * cr - sin(phi) * sr, cos(phi) * sr + sin(phi) * cr);
        vec3 dirW = T * dir2.x + B * dir2.y; // unit, in the tangent plane (world space)
        float sinBetaMax = -1.5707963;
        for (int s = 1; s <= 8; ++s) {
            if (s > steps) break;
            float r = uRadius * float(s) / float(steps);
            vec4 clip = uViewProj * vec4(P + dirW * r, 1.0);
            if (clip.w <= 0.0) continue;
            vec2 suv = clip.xy / clip.w * 0.5 + 0.5;
            if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0) continue;
            float sd = texture(uGDepth, suv).r;
            if (sd >= 0.99999) continue; // sky: no occluder along this ray
            vec4 swp = uInvViewProj * vec4(suv * 2.0 - 1.0, sd * 2.0 - 1.0, 1.0);
            vec3 S = swp.xyz / swp.w;
            float heightAbove = dot(S - P, N);
            if (heightAbove <= uBias) continue;
            float len = length(S - P);
            if (len < 1e-5) continue;
            // distance falloff (CPU twin hbaoFalloff): occluders beyond the radius fade out
            float sinB = heightAbove / len * (1.0 - smoothstep(0.75 * rad, 1.5 * rad, len));
            if (sinB > sinBetaMax) sinBetaMax = sinB;
        }
        vis += sinBetaMax > 0.0 ? clamp(cos(asin(clamp(sinBetaMax, 0.0, 1.0))), 0.0, 1.0) : 1.0;
    }
    float ao = clamp(vis / float(dirs), 0.0, 1.0);
    FragColor = vec4(pow(ao, uPower), 0.0, 0.0, 1.0);
}
