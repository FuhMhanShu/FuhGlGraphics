#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;
in vec3 vColor;
in vec2 vUV;
uniform vec3 uAlbedo;
uniform int uUseTex;
uniform sampler2D uMatTex;   // unit kTextureUnitAlbedo (3)
uniform float uAlphaCutoff;  // cut-out materials, 0 = off
uniform vec3 uCamPos;        // mirrored eye
uniform vec3 uAmbient;
uniform vec3 uSunDir;        // direction TO the sun
uniform vec3 uSunIrradiance; // sun color * intensity
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform vec3 uSkyTop;        // Water 2.0: hemispheric sky light on the mirrored geometry
uniform vec3 uSkyBottom;
uniform float uSkyScale;
out vec4 FragColor;
void main() {
    vec3 albedo = uAlbedo * vColor;
    if (uUseTex == 1) {
        vec4 texel = texture(uMatTex, vUV);
        if (texel.a < uAlphaCutoff) discard;
        albedo *= texel.rgb;
    }
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 L = normalize(uSunDir);
    // the mirrored banks were lit by the (tiny) ambient only and read as black holes in the
    // lake: add a hemispheric sky term (the sky gradient over the normal)
    vec3 skyLight = mix(uSkyBottom, uSkyTop, clamp(N.y * 0.5 + 0.5, 0.0, 1.0)) * uSkyScale * 0.45;
    vec3 col = albedo * (uAmbient + skyLight + uSunIrradiance * max(dot(N, L), 0.0));
    vec3 H = normalize(L + V);
    col += uSunIrradiance * pow(max(dot(N, H), 0.0), 64.0) * 0.6;
    if (uFogDensity > 0.0)
        col = mix(col, uFogColor, 1.0 - exp(-uFogDensity * length(vWorldPos - uCamPos)));
    FragColor = vec4(col, 1.0); // alpha 1 = geometry (alpha 0 = open sky)
}
