// P6 character surfaces (render/hair_cloth.hpp has the CPU twins): strand hair BSDF
// (Effect::HairShading) and cloth (Effect::ClothShading). The shading model of a pixel comes
// from the emissive target's alpha (-1 hair with rgb = strand tangent, -2 cloth).
uniform int uHairShadingEnabled;
uniform vec4 uHairParams;   // roughness, shift, specular, backlit
uniform float uHairScatter;
uniform int uClothShadingEnabled;
uniform vec4 uClothParams;  // sheen, sheenRoughness, sheenTint, wrap
uniform float uClothSpecular;

int gShadeModel = 0;        // 0 standard PBR, 1 hair, 2 cloth (set by main before shade())
vec3 gHairT = vec3(0.0, 1.0, 0.0);

float hcSat(float x) { return clamp(x, 0.0, 1.0); }
float hcFresnel(float f0, float c) {
    float m = 1.0 - hcSat(c);
    return f0 + (1.0 - f0) * m * m * m * m * m;
}
float hairLongitudinal(float b, float theta) {
    return exp(-0.5 * theta * theta / (b * b)) / (2.5066283 * b);
}
// Marschner R / TT / TRT + multiple-scattering diffuse, times cos (multiply by radiance)
vec3 hairBsdf(vec3 T, vec3 L, vec3 V, vec3 albedo) {
    const float n = 1.55;
    float f0 = ((1.0 - n) / (1.0 + n)) * ((1.0 - n) / (1.0 + n));
    float sinL = clamp(dot(T, L), -1.0, 1.0), sinV = clamp(dot(T, V), -1.0, 1.0);
    float cosL = sqrt(hcSat(1.0 - sinL * sinL)), cosV = sqrt(hcSat(1.0 - sinV * sinV));
    float cosThetaD = max(sqrt(hcSat(0.5 + 0.5 * (cosL * cosV + sinL * sinV))), 1e-3);
    vec3 Lp = L - T * sinL, Vp = V - T * sinV;
    float cosPhi = dot(Lp, Vp) / sqrt(dot(Lp, Lp) * dot(Vp, Vp) + 1e-4);
    float cosHalfPhi = sqrt(hcSat(0.5 + 0.5 * cosPhi));
    float r = max(uHairParams.x, 0.05);
    float b0 = r * r, b1 = 0.5 * r * r, b2 = 2.0 * r * r;
    float shift = uHairParams.y;
    float h = sinL + sinV;
    vec3 outc = vec3(0.0);
    {   // R
        float mp = hairLongitudinal(b0, h + 2.0 * shift);
        float fp = hcFresnel(f0, sqrt(hcSat(0.5 + 0.5 * dot(L, V))));
        outc += vec3(mp * 0.25 * cosHalfPhi * fp * 2.0 * uHairParams.z);
    }
    {   // TT
        float mp = hairLongitudinal(b1, h - shift);
        float a = 1.0 / (1.19 / cosThetaD + 0.36 * cosThetaD);
        float hh = cosHalfPhi * (1.0 + a * (0.6 - 0.8 * cosPhi));
        float f = hcFresnel(f0, cosThetaD * sqrt(hcSat(1.0 - hh * hh)));
        vec3 tp = pow(max(albedo, vec3(1e-4)), vec3(0.5 * sqrt(hcSat(1.0 - hh * a * hh * a)) / cosThetaD));
        float np = exp(-3.65 * cosPhi - 3.98);
        outc += tp * (mp * np * (1.0 - f) * (1.0 - f) * uHairParams.w);
    }
    {   // TRT
        float mp = hairLongitudinal(b2, h - 4.0 * shift);
        float f = hcFresnel(f0, cosThetaD * 0.5);
        vec3 tp = pow(max(albedo, vec3(1e-4)), vec3(0.8 / cosThetaD));
        float np = exp(17.0 * cosPhi - 16.78);
        outc += tp * (mp * np * (1.0 - f) * (1.0 - f) * f);
    }
    {   // multiple scattering
        vec3 fn = V - T * sinV;
        float fl = length(fn);
        fn = fl > 1e-5 ? fn / fl : vec3(0.0, 1.0, 0.0);
        float wrapNoL = hcSat((dot(fn, L) + 1.0) * 0.25);
        float kajiya = 1.0 - abs(sinL);
        float diffuse = (wrapNoL * 0.67 + kajiya * 0.33) * uHairScatter * 0.31831;
        float lum = max(dot(albedo, vec3(0.2126, 0.7152, 0.0722)), 1e-4);
        vec3 tint = pow(clamp(albedo / lum, 0.0, 4.0), vec3(0.25)); // multiple bounces saturate the color
        outc += sqrt(max(albedo, vec3(0.0))) * tint * diffuse;
    }
    return outc;
}
float clothCharlieD(float roughness, float ndoth) {
    float r = max(roughness, 0.07);
    float inv = 1.0 / r;
    float sin2 = max(1.0 - ndoth * ndoth, 0.0);
    return (2.0 + inv) * pow(sin2, inv * 0.5) / 6.2831853;
}
float clothVisibility(float ndotl, float ndotv) {
    return 1.0 / max(4.0 * (ndotl + ndotv - ndotl * ndotv), 1e-4);
}
float clothSheen(vec3 N, vec3 L, vec3 V, float roughness) {
    float ndotl = hcSat(dot(N, L)), ndotv = hcSat(dot(N, V));
    if (ndotl <= 0.0) return 0.0;
    vec3 H = normalize(L + V);
    return clothCharlieD(roughness, hcSat(dot(N, H))) * clothVisibility(ndotl, ndotv) * ndotl;
}
float clothWrap(float ndotl, float wrap) {
    return hcSat((ndotl + wrap) / ((1.0 + wrap) * (1.0 + wrap)));
}
vec3 clothSheenColor(vec3 albedo) {
    float lum = dot(albedo, vec3(0.2126, 0.7152, 0.0722));
    vec3 tint = lum > 1e-4 ? albedo / lum : vec3(1.0);
    return mix(vec3(1.0), clamp(tint, 0.0, 3.0), uClothParams.z) * uClothParams.x;
}
