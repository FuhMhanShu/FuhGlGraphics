#version 330 core
in vec3 vNormal;
in vec3 vColor;
in vec2 vUV;
uniform vec3 uAlbedo;
uniform int uUseTex;
uniform sampler2D uMatTex;
uniform vec3 uViewDir; // from the object toward the bake camera
uniform float uDepthRange; // ortho depth range (4 r): gl_FragCoord.z * range = distance from the camera
#include "leaf_card.glsl"
layout(location = 0) out vec4 oAlbedo;
layout(location = 1) out vec4 oNormal;
void main() {
    vec3 albedo = uAlbedo * vColor;
    float a = 1.0;
    if (uUseTex == 1) {
        vec4 t = texture(uMatTex, vUV);
        albedo *= t.rgb;
        if (t.a < 0.5) discard;
    }
    if (uUseTex == 0 && isLeafCard(vUV)) {
        float leaf;
        if (!leafCardCovers(vUV, 0.0, leaf)) discard;
        albedo *= leaf;
    }
    vec3 n = normalize(vNormal);
    oAlbedo = vec4(albedo, a);          // premultiplied by coverage (a = 1 where covered)
    // depth relative to the sphere centre along the view (+1 = r toward the camera, -1 = r away);
    // the camera sits 2 r in front of the centre
    float off = clamp((2.0 * (uDepthRange * 0.25) - gl_FragCoord.z * uDepthRange) / (uDepthRange * 0.25), -1.0, 1.0);
    oNormal = vec4(n * 0.5 + 0.5, off * 0.5 + 0.5); // .a = depth offset (premultiplied: coverage in oAlbedo.a)
}
