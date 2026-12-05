#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;
layout(location = 3) in vec2 aUV;
uniform mat4 uModel;
uniform mat4 uViewProj;    // mirrored camera view-projection
uniform vec4 uClipPlane;   // xyz = water plane normal (world), w = d; keep dot(p,n)+d >= 0
out vec3 vWorldPos;
out vec3 vNormal;
out vec3 vColor;
out vec2 vUV;
void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = mat3(uModel) * aNormal;
    vColor = aColor;
    vUV = aUV;
    gl_Position = uViewProj * wp;
    if (dot(wp.xyz, uClipPlane.xyz) + uClipPlane.w < 0.0)
        gl_Position.z = -2.0 * gl_Position.w; // below the water plane: clipped
}
