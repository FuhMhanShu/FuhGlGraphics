#version 330 core
// Water 2.0 flowing water (rivers, rapids, waterfall curtains). Vertex layout of the flow
// meshes: color = world flow velocity (m/s), uv.x = foam 0..1, uv.y = water depth (m).
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;
layout(location = 3) in vec2 aUV;
uniform mat4 uModel;
uniform mat3 uNormalMat;
uniform mat4 uViewProj;
out vec3 vWorldPos;
out vec3 vNormal;
out vec3 vVel;
out float vFoam;
out float vDepth;
void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = normalize(uNormalMat * aNormal);
    vVel = mat3(uModel) * aColor;
    vFoam = aUV.x;
    vDepth = aUV.y;
    gl_Position = uViewProj * wp;
}
