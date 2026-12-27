#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;
layout(location = 3) in vec2 aUV;
layout(location = 4) in mat4 aInstanceModel; // instancing (unused when uInstanced == 0)
uniform mat4 uModel;
uniform mat4 uViewProj; // includes the TAA subpixel jitter when enabled
uniform int uInstanced;
uniform mat4 uPrevModel; // movers: uModel of the last frame
uniform int uMover;      // 1 = uPrevModel holds, 0 = nothing known about earlier places
#include "vegetation_wind.glsl"
out vec3 vWorldPos;
out vec3 vWindDelta; // place in this frame minus the last one: wind (P4) and movers (motion vectors)
out vec3 vNormal;
out vec3 vColor;
out vec2 vUV;
void main() {
    mat4 model = (uInstanced == 1) ? (uModel * aInstanceModel) : uModel;
    vec4 wp = model * vec4(aPos, 1.0);
    vWindDelta = uMover == 1 ? wp.xyz - (uPrevModel * vec4(aPos, 1.0)).xyz : vec3(0.0);
    if (uVegWindBend > 0.0) {
        vec3 a = vegWindOffset(wp.xyz, model[3].xyz, uVegWindBend, uVegWind.w);
        vec3 b = vegWindOffset(wp.xyz, model[3].xyz, uVegWindBend, uVegWindPrevT);
        wp.xyz += a;
        vWindDelta += a - b;
    }
    vWorldPos = wp.xyz;
    vNormal = mat3(model) * aNormal;
    vColor = aColor;
    vUV = aUV;
    gl_Position = uViewProj * wp;
}
