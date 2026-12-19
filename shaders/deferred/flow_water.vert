#version 330 core
// Water 2.0 flowing water (rivers, rapids, waterfall curtains). Vertex layout of the flow
// meshes: color = world flow velocity (m/s), uv.x = foam 0..1, uv.y = water depth (m).
// Curtains (uIsCurtain = 1) encode the fall time since the lip in the velocity:
// t = -velocity.y / g (river.cpp buildRiverMeshes).
//
// Animation (water::FlowWaterAnimation): standing waves in foamy rapids and disturbances
// travelling down a curtain displace the vertex along its normal. CPU twin:
// water::flowDisplacement() - keep both in sync.
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;
layout(location = 3) in vec2 aUV;
uniform mat4 uModel;
uniform mat3 uNormalMat;
uniform mat4 uViewProj;
uniform float uTime;
uniform int uIsCurtain;
uniform float uFlowRate;
uniform float uStandingWaves;
uniform float uCurtainWobble;
out vec3 vWorldPos;
out vec3 vNormal;
out vec3 vVel;
out float vFoam;
out float vDepth;
out float vFallTime;
out float vAcross;
out float vEdge;
const float kG = 9.81;
void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vec3 n = normalize(uNormalMat * aNormal);
    vec3 vel = mat3(uModel) * aColor;
    float rate = clamp(uFlowRate, 0.0, 2.0);
    vec3 p = wp.xyz;
    float tf = max(-vel.y / kG, 0.0);
    float hl = length(vel.xz);
    float across = hl > 1e-4 ? (-p.x * vel.z + p.z * vel.x) / hl : p.x;
    float d;
    if (uIsCurtain == 0) {
        float sw = sin(p.x * 1.7 + 1.3 * sin(p.z * 0.6)) * sin(p.z * 1.9 + 1.1 * sin(p.x * 0.5)) *
                   (0.75 + 0.25 * sin(uTime * 2.3 + p.x * 0.4 + p.z * 0.3));
        d = uStandingWaves * clamp(aUV.x, 0.0, 1.0) * rate * sw;
    } else {
        float e = uTime - tf; // the moment this water left the lip: disturbances fall with it
        float w = 0.6 * sin(e * 5.3 + across * 0.9) + 0.4 * sin(e * 2.1 - across * 1.7 + 1.3);
        d = uCurtainWobble * min(rate, 1.5) * min(tf * 2.0, 1.0) * (1.0 + tf) * w;
    }
    wp.xyz += n * d;
    vWorldPos = wp.xyz;
    vNormal = n;
    vVel = vel;
    vFoam = aUV.x;
    vDepth = aUV.y;
    vFallTime = tf;
    vAcross = across;
    vEdge = clamp(length(aNormal) - 1.0, 0.0, 1.0); // curtains: |n| = 1 + sideways position
    gl_Position = uViewProj * wp;
}
