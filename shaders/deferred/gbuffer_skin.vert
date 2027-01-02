#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;
layout(location = 3) in vec2 aUV;
layout(location = 5) in vec4 aJoints;
layout(location = 6) in vec4 aWeights;
layout(std140) uniform Palette { mat4 uPalette[256]; }; // anim::kMaxPaletteJoints, bound to anim::kPaletteBinding
uniform mat4 uModel;
uniform mat4 uViewProj;
uniform mat4 uPrevModel; // movers: uModel of the last frame
uniform int uMover;
out vec3 vWorldPos;
out vec3 vWindDelta; // movers: place now minus last frame (the bones count as still)
out vec3 vNormal;
out vec3 vColor;
out vec2 vUV;
void main() {
    mat4 skin = aWeights.x * uPalette[int(aJoints.x)]
              + aWeights.y * uPalette[int(aJoints.y)]
              + aWeights.z * uPalette[int(aJoints.z)]
              + aWeights.w * uPalette[int(aJoints.w)];
    vec4 local = skin * vec4(aPos, 1.0);
    vec4 wp = uModel * local;
    vWorldPos = wp.xyz;
    vWindDelta = uMover == 1 ? wp.xyz - (uPrevModel * local).xyz : vec3(0.0);
    vNormal = mat3(uModel) * mat3(skin) * aNormal;
    vColor = aColor;
    vUV = aUV;
    gl_Position = uViewProj * wp;
}
