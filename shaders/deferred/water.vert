#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;
layout(location = 3) in vec2 aUV;
uniform mat4 uModel;
uniform mat4 uViewProj;
uniform float uTime;
uniform int uWaveCount;
uniform vec4 uWaveA[32]; // xy = direction, z = amplitude, w = k (2*pi/wavelength)
uniform vec4 uWaveB[32]; // x = omega, y = Q (horizontal coefficient), z = phase (G43)
out vec3 vWorldPos;
out vec3 vNormal;
out float vCrest;   // wave height / maxWaveHeight, ~[-1, 1]
out vec2 vLocalXZ;
out float vJacobian; // G43: det of the horizontal displacement Jacobian (< ~0.4 = folding crest)
out float vCrestRms; // G43: height / (2 * rms height) ~ 1 at a significant wave crest
void main() {
    vec2 xz = aPos.xz;
    vec3 p = vec3(xz.x, 0.0, xz.y);
    vec3 dPdx = vec3(1.0, 0.0, 0.0);
    vec3 dPdz = vec3(0.0, 0.0, 1.0);
    float height = 0.0, maxA = 1e-5;
    float jxx = 1.0, jzz = 1.0, jxz = 0.0, sumA2 = 1e-8;
    for (int i = 0; i < 32; ++i) {
        if (i >= uWaveCount) break;
        vec2 d = normalize(uWaveA[i].xy);
        float a = uWaveA[i].z;
        float k = uWaveA[i].w;
        float omega = uWaveB[i].x;
        float q = uWaveB[i].y;
        float ph = k * dot(d, xz) - omega * uTime + uWaveB[i].z;
        float s = sin(ph), c = cos(ph);
        float qs = q * k * a * s;
        jxx -= qs * d.x * d.x;
        jzz -= qs * d.y * d.y;
        jxz -= qs * d.x * d.y;
        p.x += q * a * d.x * c;
        p.z += q * a * d.y * c;
        p.y += a * s;
        height += a * s;
        maxA += a;
        sumA2 += 0.5 * a * a;
        float wa = k * a;
        dPdx += vec3(-q * d.x * d.x * wa * s, d.x * wa * c, -q * d.x * d.y * wa * s);
        dPdz += vec3(-q * d.x * d.y * wa * s, d.y * wa * c, -q * d.y * d.y * wa * s);
    }
    vec3 n = normalize(cross(dPdz, dPdx));
    vec4 wp = uModel * vec4(p, 1.0);
    vWorldPos = wp.xyz;
    vNormal = normalize(mat3(uModel) * n);
    vCrest = height / maxA;
    vLocalXZ = xz;
    vJacobian = jxx * jzz - jxz * jxz;
    vCrestRms = height / (2.0 * sqrt(sumA2));
    gl_Position = uViewProj * wp;
}
