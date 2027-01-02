#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;
in vec3 vColor;
in vec2 vUV;
uniform vec3 uColor;        // linear
uniform float uRoughness;
uniform float uSoftness;    // how far light wraps around: 0 cloth, 0.3 skin
uniform int uUseTexture;
uniform sampler2D uTexture; // sRGB values, like the albedo textures of the forward renderer
uniform vec3 uCamPos;
uniform vec3 uToLight;
uniform vec3 uLight;
uniform vec3 uSky;
uniform vec3 uGround;
uniform vec3 uFogColor;     // display value, as in the forward renderer
uniform float uFogDensity;
out vec4 FragColor;
void main() {
    vec3 albedo = uColor * vColor;
    if (uUseTexture == 1) { vec3 t = texture(uTexture, vUV).rgb; albedo *= t * t; }
    vec3 N = normalize(vNormal), V = normalize(uCamPos - vWorldPos), H = normalize(uToLight + V);
    float facing = dot(N, uToLight);
    // Red travels further under the skin than green and blue, so the edge of the light turns warm.
    vec3 wrap = uSoftness * vec3(1.0, 0.45, 0.3);
    vec3 direct = clamp((vec3(facing) + wrap) / (1.0 + wrap), 0.0, 1.0);
    float gloss = 2.0 / max(uRoughness * uRoughness * uRoughness * uRoughness, 0.001) - 2.0;
    float fresnel = 0.04 + 0.96 * pow(1.0 - max(dot(H, V), 0.0), 5.0);
    float shine = fresnel * (gloss + 8.0) / 25.1 * pow(max(dot(N, H), 0.0), max(gloss, 1.0)) * max(facing, 0.0);
    vec3 lit = albedo * (direct * uLight + mix(uGround, uSky, N.y * 0.5 + 0.5)) + shine * uLight;
    vec3 shown = pow(clamp(lit, 0.0, 1.0), vec3(1.0 / 2.2));
    if (uFogDensity > 0.0) shown = mix(shown, uFogColor, 1.0 - exp(-uFogDensity * length(vWorldPos - uCamPos)));
    FragColor = vec4(shown, 1.0);
}
