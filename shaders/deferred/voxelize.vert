#version 430 core
// P7 voxelization (render/voxel_gi.hpp): every triangle is rasterized orthographically along
// one axis (uVoxAxis 0 = x, 1 = y, 2 = z) into a resolution^2 viewport; the fragment shader
// stores the surface into the voxel under it. Three passes cover every orientation.
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;
layout(location = 3) in vec2 aUV;
layout(location = 4) in mat4 aInstanceModel;
uniform mat4 uModel;
uniform int uInstanced;
uniform vec4 uVoxGrid; // origin xyz, extent w
uniform int uVoxAxis;
out vec3 vWorldPos;
out vec3 vNormal;
out vec3 vColor;
out vec2 vUV;
void main() {
    mat4 model = (uInstanced == 1) ? (uModel * aInstanceModel) : uModel;
    vec4 wp = model * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = mat3(model) * aNormal;
    vColor = aColor;
    vUV = aUV;
    vec3 u = (wp.xyz - uVoxGrid.xyz) / uVoxGrid.w * 2.0 - 1.0;
    vec3 c = uVoxAxis == 0 ? u.zyx : (uVoxAxis == 1 ? u.xzy : u.xyz);
    gl_Position = vec4(c, 1.0); // geometry outside the volume is clipped (z) or off screen
}
