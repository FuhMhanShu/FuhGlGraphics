#version 330 core
in vec3 vWorldPos;
in vec2 vCorner;
flat in ivec2 vViews;
flat in float vBlend;
flat in mat3 vRot;
flat in vec4 vToCamR;
#include "../material/block.glsl" // uMetallic, uRoughness, uAo, uEmissive
uniform sampler2D uImpAlbedo; // unit 3
uniform sampler2D uImpNormal; // unit 4
uniform int uImpViews;
uniform float uSss;
uniform uint uMaterialId;
uniform mat4 uPrevViewProj;
uniform mat4 uViewProj;
uniform vec2 uResolution;
uniform int uSrgbAlbedo;
layout(location = 0) out vec4 oAlbedo;
layout(location = 1) out vec4 oNormal;
layout(location = 2) out vec4 oPbr;
layout(location = 3) out vec4 oEmissive;
layout(location = 4) out vec2 oMotion;
layout(location = 5) out vec4 oMatId;
void main() {
    // crossfade of the two nearest views (premultiplied, so mixing is exact)
    float fv = float(uImpViews);
    vec2 uv0 = vec2((float(vViews.x) + vCorner.x * 0.5 + 0.5) / fv, vCorner.y * 0.5 + 0.5);
    vec2 uv1 = vec2((float(vViews.y) + vCorner.x * 0.5 + 0.5) / fv, vCorner.y * 0.5 + 0.5);
    vec4 a = mix(texture(uImpAlbedo, uv0), texture(uImpAlbedo, uv1), vBlend);
    // mip levels average the coverage down: scale it back up with the level (keeps far crowns dense)
    vec2 texel = uv0 * vec2(textureSize(uImpAlbedo, 0));
    float lod = max(0.5 * log2(max(dot(dFdx(texel), dFdx(texel)), dot(dFdy(texel), dFdy(texel)))), 0.0);
    if (a.a * (1.0 + 0.25 * lod) < 0.5) discard;
    // normal + depth unfiltered from the nearer view: averaged leaf normals (mips, view blend)
    // would flatten the per-leaf light and shade the mesh has
    vec2 uvN = vBlend < 0.5 ? uv0 : uv1;
    vec4 nn = textureLod(uImpNormal, uvN, 0.0);
    float covN = textureLod(uImpAlbedo, uvN, 0.0).a;
    if (covN < 0.5) { // a hole in the nearer view at full resolution: fall back to the filtered normal
        nn = mix(texture(uImpNormal, uv0), texture(uImpNormal, uv1), vBlend);
        covN = a.a;
    }
    vec3 albedo = a.rgb / a.a;
    vec3 N = normalize(vRot * (nn.rgb / covN * 2.0 - 1.0));
    // depth impostor: move the pixel to the baked surface depth, so shadows, AO and fog see the
    // crown's real 3D shape instead of a flat card
    float off = nn.a / covN * 2.0 - 1.0 + 0.08; // small bias toward the viewer: filtered depths sit behind the leaves (self-shadowing)
    vec3 wp = vWorldPos + vToCamR.xyz * (off * vToCamR.w);
    vec4 clip = uViewProj * vec4(wp, 1.0);
    gl_FragDepth = clamp(clip.z / clip.w * 0.5 + 0.5, 0.0, 1.0);
    if (uSrgbAlbedo == 1) albedo = pow(max(albedo, vec3(0.0)), vec3(2.2));
    oAlbedo = vec4(albedo, 1.0);
    oNormal = vec4(N * 0.5 + 0.5, 1.0);
    oPbr = vec4(uMetallic, uRoughness, uAo, uSss);
    oEmissive = vec4(uEmissive, 1.0);
    vec2 curUV = gl_FragCoord.xy / uResolution;
    vec4 prevClip = uPrevViewProj * vec4(wp, 1.0);
    vec2 prevUV = prevClip.xy / max(abs(prevClip.w), 1e-5) * 0.5 + 0.5;
    if (prevClip.w < 0.0) prevUV = curUV;
    oMotion = prevUV - curUV;
    oMatId = vec4(float(uMaterialId & 255u), float((uMaterialId >> 8) & 255u),
                  float((uMaterialId >> 16) & 255u), float((uMaterialId >> 24) & 255u)) / 255.0;
}
