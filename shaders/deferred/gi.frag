#version 330 core
in vec2 vUV;
uniform sampler2D uHdr;     // unit 0: lit HDR scene
uniform sampler2D uGAlbedo; // unit 1
uniform sampler2D uGNormal; // unit 2
uniform sampler2D uGDepth;  // unit 3
uniform mat4 uInvViewProj;
uniform mat4 uViewProj;     // non-jittered (march projection)
uniform int uGiEnabled;
uniform float uStrength;
uniform int uCones;         // 1..4
uniform int uSteps;         // 1..32
uniform float uMaxDist;     // world units
uniform float uThickness;   // hit thickness in world units
uniform float uRotSeed;
out vec4 FragColor;
float edgeFade(vec2 uv) {
    const float m = 0.08;
    float fx = min(min(uv.x, 1.0 - uv.x) / m, 1.0);
    float fy = min(min(uv.y, 1.0 - uv.y) / m, 1.0);
    return min(fx, fy) * min(fx, fy) * (3.0 - 2.0 * min(fx, fy));
}
void main() {
    vec3 hdr = texture(uHdr, vUV).rgb;
    if (uGiEnabled != 1) { FragColor = vec4(hdr, 1.0); return; }
    float depth = texture(uGDepth, vUV).r;
    if (depth >= 0.99999) { FragColor = vec4(hdr, 1.0); return; } // sky: no GI
    vec4 wp = uInvViewProj * vec4(vUV * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    vec3 P = wp.xyz / wp.w;
    vec3 N = normalize(texture(uGNormal, vUV).rgb * 2.0 - 1.0);
    vec3 albedo = texture(uGAlbedo, vUV).rgb;
    vec3 up = abs(N.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 T = normalize(cross(up, N));
    vec3 B = cross(N, T);
    float rot = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233)) + uRotSeed) * 43758.5453) * 6.2831853;
    float cr = cos(rot), sr = sin(rot);
    int cones = clamp(uCones, 1, 4);
    int steps = clamp(uSteps, 1, 32);
    vec3 irradiance = vec3(0.0);
    for (int c = 0; c < 4; ++c) {
        if (c >= cones) break;
        float phi = 6.2831853 * float(c) / float(cones) + 0.0;
        vec2 dir2 = vec2(cos(phi) * cr - sin(phi) * sr, cos(phi) * sr + sin(phi) * cr);
        // cone axis tilted 45 deg from N toward the tangent direction, spread by the cone
        vec3 axis = normalize(N * 0.7071 + (T * dir2.x + B * dir2.y) * 0.7071);
        float coneW = 0.35; // half-angle-ish weight falloff
        for (int s = 1; s <= 32; ++s) {
            if (s > steps) break;
            float t = uMaxDist * float(s) / float(steps);
            vec3 sp = P + axis * t;
            vec4 clip = uViewProj * vec4(sp, 1.0);
            if (clip.w <= 0.0) break;
            vec2 suv = clip.xy / clip.w * 0.5 + 0.5;
            if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0) break;
            float sd = texture(uGDepth, suv).r;
            vec4 swp = uInvViewProj * vec4(suv * 2.0 - 1.0, sd * 2.0 - 1.0, 1.0);
            vec3 S = swp.xyz / swp.w;
            float dist = length(S - P);
            if (dist > t + uThickness) continue; // surface still beyond the march point: keep marching
            // hit: sample the lit scene color, weight by cone solid angle + distance falloff
            vec3 hitCol = texture(uHdr, suv).rgb;
            float w = exp(-dist * 0.35) * (1.0 - coneW * (float(s) / float(steps)));
            irradiance += hitCol * max(w, 0.0);
            break; // one bounce per cone step (single-bounce GI)
        }
    }
    irradiance /= float(cones);
    vec3 indirect = albedo * irradiance * uStrength * edgeFade(vUV);
    FragColor = vec4(hdr + indirect, 1.0);
}
