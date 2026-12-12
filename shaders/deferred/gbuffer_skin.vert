#version 430 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;
layout(location = 3) in vec2 aUV;
layout(location = 5) in vec4 aJoints;
layout(location = 6) in vec4 aWeights;
layout(std430, binding = 0) buffer Palette { mat4 uPalette[]; };
uniform mat4 uModel;
uniform mat4 uViewProj;
out vec3 vWorldPos;
out vec3 vWindDelta; // P4: no wind on skinned meshes
out vec3 vNormal;
out vec3 vColor;
out vec2 vUV;
void main() {
    mat4 skin = aWeights.x * uPalette[int(aJoints.x)]
              + aWeights.y * uPalette[int(aJoints.y)]
              + aWeights.z * uPalette[int(aJoints.z)]
              + aWeights.w * uPalette[int(aJoints.w)];
    vec4 wp = uModel * (skin * vec4(aPos, 1.0));
    vWorldPos = wp.xyz;
    vWindDelta = vec3(0.0);
    vNormal = mat3(uModel) * mat3(skin) * aNormal;
    vColor = aColor;
    vUV = aUV;
    gl_Position = uViewProj * wp;
}
