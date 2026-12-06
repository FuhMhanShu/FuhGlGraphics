
in vec3 vWorldPos;
in vec3 vNormal;
in vec4 vTangent;
in vec2 vUv;
in vec4 vColor;
flat in uvec2 vMeta;
in vec3 vBindPos;
in vec3 vBindNormal;
in vec4 vSkinRot;
in vec4 vWrinkle0;
in vec4 vWrinkle1;
in vec4 vSurface;

layout(location = 0) out vec4 oDiffuse;   // rgb diffuse radiance, a = SSS strength
layout(location = 1) out vec4 oSpecular;  // rgb specular radiance
layout(location = 2) out vec4 oNormal;    // world normal * 0.5 + 0.5 (SSSS normal weighting)

layout(location = 0) uniform mat4 uModel;

layout(std140, binding = 0) uniform CharacterLights {
    vec4 cameraPos;
    vec4 skyColor;
    vec4 groundColor;
    ivec4 lightCount;
    vec4 lightPosType[8];
    vec4 lightColor[8];
};

const float PI = 3.14159265;

vec3 qRotate(vec4 r, vec3 v) { return v + 2.0 * cross(r.xyz, cross(r.xyz, v) + r.w * v); }
vec3 decodeNormalRG(vec2 rg) {
    vec2 xy = rg * 2.0 - 1.0;
    return vec3(xy, sqrt(max(0.0, 1.0 - dot(xy, xy))));
}
float D_GGX(float NdotH, float r) {
    float a2 = r * r * r * r;
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}
float V_SmithCorrelated(float NdotV, float NdotL, float r) {
    float a2 = r * r * r * r;
    float gv = NdotL * sqrt(NdotV * NdotV * (1.0 - a2) + a2);
    float gl = NdotV * sqrt(NdotL * NdotL * (1.0 - a2) + a2);
    return 0.5 / max(gv + gl, 1e-5);
}
vec3 F_Schlick(vec3 f0, float VdotH) { return f0 + (1.0 - f0) * pow(1.0 - VdotH, 5.0); }
// Karis' analytic environment BRDF (scale, bias)
vec2 envBrdf(float NdotV, float r) {
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 q = r * c0 + c1;
    float a004 = min(q.x * q.x, exp2(-9.28 * NdotV)) * q.x + q.y;
    return vec2(-1.04, 1.04) * a004 + q.zw;
}
// Lagarde: specular occlusion from AO
float specularOcclusion(float NdotV, float ao, float r) {
    return clamp(pow(NdotV + ao, exp2(-16.0 * r - 1.0)) - 1.0 + ao, 0.0, 1.0);
}
vec3 hemisphere(vec3 dir) { return mix(groundColor.rgb, skyColor.rgb, dir.y * 0.5 + 0.5); }
// light i: direction toward the light + radiance
void lightAt(int i, vec3 P, out vec3 L, out vec3 Lc) {
    vec4 pt = lightPosType[i];
    if (pt.w < 0.5) {
        L = normalize(-pt.xyz);
        Lc = lightColor[i].rgb;
    } else {
        vec3 d = pt.xyz - P;
        float d2 = max(dot(d, d), 1e-6);
        L = d * inversesqrt(d2);
        float range = max(lightColor[i].w, 1e-3);
        float win = clamp(1.0 - (d2 * d2) / (range * range * range * range), 0.0, 1.0);
        Lc = lightColor[i].rgb * win * win / d2;
    }
}
// bind-space normal -> world (skin rotation of the vertex, then the model normal matrix)
vec3 bindToWorld(vec3 nb) {
    mat3 nm = transpose(inverse(mat3(uModel)));
    return normalize(nm * qRotate(vSkinRot, nb));
}
