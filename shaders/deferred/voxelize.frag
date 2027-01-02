#version 430 core
// P7 voxelization: albedo (linear), normal and emission of the surface into its voxel.
in vec3 vWorldPos;
in vec3 vNormal;
in vec3 vColor;
in vec2 vUV;
#include "../material/block.glsl"
uniform sampler2D uMatTex;   // unit kTextureUnitAlbedo (3)
uniform sampler2D uEmissiveTex; // unit 9: Material::emissiveMap
uniform int uSrgbAlbedo;
uniform vec4 uVoxGrid;
uniform float uVoxRes;
layout(rgba8, binding = 0) writeonly uniform image3D uVoxAlbedo;
layout(rgba8, binding = 1) writeonly uniform image3D uVoxNormal;
layout(rgba16f, binding = 2) writeonly uniform image3D uVoxEmissive;
void main() {
    vec3 u = (vWorldPos - uVoxGrid.xyz) / uVoxGrid.w;
    if (any(lessThan(u, vec3(0.0))) || any(greaterThanEqual(u, vec3(1.0)))) discard;
    ivec3 c = ivec3(u * uVoxRes);
    vec3 albedo = uAlbedo * vColor;
    vec3 glow = (uMaterialMaps & 1) != 0 ? texture(uEmissiveTex, vUV).rgb : vec3(1.0);
    if (uUseTex == 1) {
        vec4 texel = texture(uMatTex, vUV);
        if (texel.a < uAlphaCutoff) discard;
        albedo *= texel.rgb;
    }
    if (uSrgbAlbedo == 1) glow = pow(glow, vec3(2.2));
    if (uSrgbAlbedo == 1) albedo = pow(max(albedo, vec3(0.0)), vec3(2.2));
    vec3 n = vNormal;
    float l = length(n);
    n = l > 1e-6 ? n / l : vec3(0.0, 1.0, 0.0);
    imageStore(uVoxAlbedo, c, vec4(clamp(albedo, 0.0, 1.0), 1.0));
    imageStore(uVoxNormal, c, vec4(n * 0.5 + 0.5, 1.0));
    imageStore(uVoxEmissive, c, vec4(uEmissive * glow, 1.0));
}
