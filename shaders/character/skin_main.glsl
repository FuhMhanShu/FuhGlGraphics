
layout(std140, binding = 1) uniform SkinParams {
    vec4 lobes;          // r0, r1, mix, f0
    vec4 detail;         // strength, tiling, fadeStart, fadeEnd
    vec4 wrinkle;        // strength, tiling, cavityStrength, translucency
    vec4 headCenter;     // xyz, sssWidth
    vec4 wrinkleWeights[2];
    vec4 wrinkleAngles[2];
    vec4 scatter;        // falloff rgb, sss strength
    vec4 zombie;         // decay, wetness
    vec4 woundColor;
    vec4 tone;           // freckles, redness, mottle
};

// --- procedural noise in bind space (sticks to the skin in every pose) ---
float hash31(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}
float vnoise(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = mix(mix(hash31(i), hash31(i + vec3(1, 0, 0)), f.x), mix(hash31(i + vec3(0, 1, 0)), hash31(i + vec3(1, 1, 0)), f.x), f.y);
    float b = mix(mix(hash31(i + vec3(0, 0, 1)), hash31(i + vec3(1, 0, 1)), f.x), mix(hash31(i + vec3(0, 1, 1)), hash31(i + vec3(1, 1, 1)), f.x), f.y);
    return mix(a, b, f.z);
}
// Worley F1 + the random value of the nearest cell
vec2 worley(vec3 p) {
    vec3 i = floor(p);
    float best = 9.0, id = 0.0;
    for (int z = -1; z <= 1; ++z)
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x) {
                vec3 c = i + vec3(x, y, z);
                vec3 j = vec3(hash31(c), hash31(c + 17.1), hash31(c + 41.7));
                float d = length(c + j - p);
                if (d < best) { best = d; id = hash31(c + 7.3); }
            }
    return vec2(best, id);
}
// skin color variation: mottling, flush zones, freckles, pore-scale speckle (face + hands)
vec3 skinTone(vec3 albedo, uint region) {
    vec3 p = vBindPos;
    vec3 q = (p - headCenter.xyz) / 0.23;               // head space (head heights)
    float face = region == 1u ? 1.0 : 0.0;
    float exposed = (region == 1u || region == 4u || region == 0u) ? 1.0 : 0.0;
    // low-frequency mottling: luminance + a slight red/yellow hue drift
    float m = vnoise(p * 28.0) * 0.6 + vnoise(p * 75.0) * 0.4 - 0.5;
    albedo *= 1.0 + tone.z * 0.09 * m * exposed;
    albedo = mix(albedo, albedo * vec3(1.04, 0.97, 0.95), clamp(tone.z * m * 2.0, 0.0, 1.0) * exposed);
    // flush: cheeks, nose tip, ears and around the mouth carry more blood
    float cheeks = exp(-((abs(q.x) - 0.17) * (abs(q.x) - 0.17) / 0.006 + (q.y + 0.09) * (q.y + 0.09) / 0.01));
    float nose = exp(-(q.x * q.x / 0.002 + (q.y + 0.14) * (q.y + 0.14) / 0.004)) * step(0.3, q.z);
    float ears = smoothstep(0.32, 0.4, abs(q.x)) * exp(-(q.y + 0.05) * (q.y + 0.05) / 0.02);
    float mouth = exp(-(q.x * q.x / 0.015 + (q.y + 0.3) * (q.y + 0.3) / 0.004)) * 0.5;
    float flush = clamp(cheeks + nose + ears + mouth, 0.0, 1.0) * tone.y * face;
    albedo = mix(albedo, albedo * vec3(1.05, 0.82, 0.8), flush * 0.6);
    // freckles: Worley cells (~4 mm), only some cells, denser on nose bridge and cheeks
    float zone = exp(-(q.x * q.x / 0.06 + (q.y + 0.08) * (q.y + 0.08) / 0.02)) * step(0.2, q.z);
    vec2 w = worley(p * 240.0);
    float spot = smoothstep(0.32, 0.12, w.x) * step(w.y, tone.x * (0.25 + 0.75 * zone));
    albedo = mix(albedo, albedo * vec3(0.74, 0.58, 0.46), spot * face * (0.5 + 0.5 * zone));
    // pore-scale speckle
    albedo *= 0.975 + 0.05 * vnoise(p * 900.0) * exposed;
    return albedo;
}
layout(binding = 0) uniform sampler2D uDetailNormal;
layout(binding = 1) uniform sampler2D uWrinkleNormal;

// strand hair: Kajiya-Kay with two shifted highlights (Scheuermann) along the strand
// tangent -- white primary (surface reflection, shifted to the root), hair-colored secondary
// (light through the fiber, shifted to the tip); roots darker (volume self-shadowing)
void shadeHair(vec3 N, vec3 albedo) {
    // split the ribbon into tapered fibers of random length (no flat bands, no cut ends);
    // the per-ribbon seed comes from the strand's color tint
    if (vColor.a < 0.5) { // eyelash: one tapered dark fiber, no splitting
        if (abs(vUv.x - 0.5) > mix(0.5, 0.08, vUv.y)) discard;
    } else {
    float seed = fract(vColor.r * 91.7 + vColor.g * 37.13 + vColor.b * 11.9);
    const float FIBERS = 7.0;
    float t = vUv.x * FIBERS + seed * 3.0;
    float fid = floor(t);
    float r1 = hash31(vec3(fid, seed * 113.0, 1.7)), r2 = hash31(vec3(fid, seed * 71.0, 9.3));
    float halfW = mix(0.42, 0.1, vUv.y) * (0.65 + 0.35 * r1);
    float len = 0.7 + 0.3 * r2;
    if (abs(fract(t) - 0.5) > halfW || vUv.y > len || r1 < 0.1) discard;
    albedo *= 0.85 + 0.3 * r2;
    }
    vec3 T = normalize(vTangent.xyz);
    vec3 V = normalize(cameraPos.xyz - vWorldPos);
    if (dot(N, V) < 0.0) N = -N;                         // double-sided ribbons
    float strandNoise = fract(sin(dot(floor(vBindPos.xz * 900.0), vec2(12.9898, 78.233))) * 43758.5453);
    float rootShade = mix(0.35, 1.0, smoothstep(0.0, 0.6, vUv.y));
    float ao = vSurface.g * rootShade;
    vec3 T1 = normalize(T + N * (-0.12 + 0.08 * strandNoise));
    vec3 T2 = normalize(T + N * (0.18 + 0.08 * strandNoise));
    vec3 diffuse = vec3(0.0), spec = vec3(0.0);
    for (int i = 0; i < lightCount.x; ++i) {
        vec3 L, Lc;
        lightAt(i, vWorldPos, L, Lc);
        float wrap = clamp(dot(N, L) * 0.6 + 0.4, 0.0, 1.0);
        float sinTL = sqrt(max(1.0 - dot(T, L) * dot(T, L), 0.0));
        diffuse += Lc * wrap * mix(0.5, 1.0, sinTL) / PI;
        vec3 H = normalize(L + V);
        float th1 = dot(T1, H), th2 = dot(T2, H);
        float s1 = pow(sqrt(max(1.0 - th1 * th1, 0.0)), 90.0);
        float s2 = pow(sqrt(max(1.0 - th2 * th2, 0.0)), 22.0) * (0.6 + 0.4 * strandNoise);
        spec += Lc * wrap * (vec3(0.16) * s1 + albedo * 0.45 * s2);
    }
    diffuse += hemisphere(N) * 0.8;
    oDiffuse = vec4(diffuse * albedo * ao, 0.0);
    oSpecular = vec4(spec * ao, 1.0);
    oNormal = vec4(N * 0.5 + 0.5, 1.0);
}

void main() {
    uint region = vMeta.x;
    uint material = vMeta.y;
    if (region == 8u) { shadeHair(normalize(vNormal), vColor.rgb); return; }
    vec3 N = normalize(vNormal);
    vec3 nb0 = normalize(vBindNormal);
    vec3 nb = nb0;
    float cavity = vSurface.r;
    float ao = vSurface.g;
    float transl = vSurface.b * wrinkle.w;
    float roughOff = (vSurface.a - 0.5) * 0.8;
    float extraRough = 0.0;
    float viewDist = length(cameraPos.xyz - vWorldPos);

#ifdef FEATURE_WRINKLES
    // wrinkle maps: zone mask x expression weight, crease normal rotated per zone
    vec2 hp = (vBindPos.xy - headCenter.xy) * wrinkle.y;
    vec2 pert = vec2(0.0);
    float crease = 0.0;
    for (int i = 0; i < 8; ++i) {
        float m = i < 4 ? vWrinkle0[i] : vWrinkle1[i - 4];
        float w = wrinkleWeights[i / 4][i % 4];
        float s = m * w;
        if (s <= 0.002) continue;
        float ang = wrinkleAngles[i / 4][i % 4];
        float c = cos(ang), sn = sin(ang);
        vec2 uv = vec2(c * hp.x + sn * hp.y, -sn * hp.x + c * hp.y);
        vec3 t = decodeNormalRG(texture(uWrinkleNormal, uv).rg);
        pert += vec2(c * t.x - sn * t.y, sn * t.x + c * t.y) * s;
        crease += length(t.xy) * s;
    }
    nb = normalize(nb + vec3(pert * wrinkle.x, 0.0));
    extraRough += 0.15 * min(crease, 1.0);
    cavity *= 1.0 - 0.4 * min(crease, 1.0);
#endif

#ifdef FEATURE_DETAIL
    // pores: triplanar in bind space (sticks to the skin), whiteout blend, faded with the
    // camera distance and the sampled mip level (no shimmering when minified)
    vec3 P = vBindPos * detail.y;
    float lod = textureQueryLod(uDetailNormal, P.xy).x;
    float fade = (1.0 - smoothstep(detail.z, detail.w, viewDist)) * (1.0 - smoothstep(3.0, 6.0, lod));
    if (fade > 0.001 && region != 3u) {
        vec3 bw = pow(abs(nb0), vec3(4.0));
        bw /= (bw.x + bw.y + bw.z);
        float k = detail.x * fade;
        vec3 tx = decodeNormalRG(texture(uDetailNormal, P.zy).rg);
        vec3 ty = decodeNormalRG(texture(uDetailNormal, P.xz).rg);
        vec3 tz = decodeNormalRG(texture(uDetailNormal, P.xy).rg);
        tx.xy *= k; ty.xy *= k; tz.xy *= k;
        vec3 nX = vec3(tx.xy + nb.zy, abs(tx.z) * nb.x);
        vec3 nY = vec3(ty.xy + nb.xz, abs(ty.z) * nb.y);
        vec3 nZ = vec3(tz.xy + nb.xy, abs(tz.z) * nb.z);
        nb = normalize(nX.zyx * bw.x + nY.xzy * bw.y + nZ.xyz * bw.z);
        float micro = length(tx.xy) * bw.x + length(ty.xy) * bw.y + length(tz.xy) * bw.z;
        cavity *= 1.0 - 0.35 * clamp(micro, 0.0, 1.0);
    }
#endif
    // apply the bind-space perturbation to the interpolated world normal
    N = normalize(N + (bindToWorld(nb) - bindToWorld(nb0)));

    bool skin = material == 0u && region != 2u && region != 3u && region != 6u;
    bool wound = region == 7u;
    float r0 = clamp(lobes.x + roughOff + extraRough, 0.06, 1.0);
    float r1 = clamp(lobes.y + 0.5 * roughOff + extraRough, 0.04, 1.0);
    if (wound) { r0 *= 1.0 - 0.6 * zombie.y; r1 *= 1.0 - 0.6 * zombie.y; }
    float lobeMix = skin ? lobes.z : 0.0;
    vec3 f0 = vec3(lobes.w);
    vec3 albedo = vColor.rgb;
    if (material == 0u) albedo = skinTone(albedo, region);
    vec3 V = normalize(cameraPos.xyz - vWorldPos);
    float NdotV = max(dot(N, V), 1e-4);
    float specOcc = mix(1.0, cavity, wrinkle.z);

    vec3 diffuse = vec3(0.0);
    vec3 spec = vec3(0.0);
    for (int i = 0; i < lightCount.x; ++i) {
        vec3 L, Lc;
        lightAt(i, vWorldPos, L, Lc);
        float NdotL = dot(N, L);
        diffuse += max(NdotL, 0.0) / PI * Lc;
        if (skin && transl > 0.0) { // back-lit thin parts (red-heavy transmission)
            float back = max(0.3 - NdotL, 0.0) / 1.3 * pow(max(dot(V, -L), 0.0), 2.0);
            diffuse += Lc * transl * back * scatter.rgb / PI;
        }
        if (NdotL > 0.0) {
            vec3 H = normalize(V + L);
            float NdotH = max(dot(N, H), 0.0);
            float VdotH = max(dot(V, H), 0.0);
            float lobe0 = D_GGX(NdotH, r0) * V_SmithCorrelated(NdotV, NdotL, r0);
#ifdef FEATURE_DUAL_LOBE
            float lobe1 = D_GGX(NdotH, r1) * V_SmithCorrelated(NdotV, NdotL, r1);
            float lobe = mix(lobe0, lobe1, lobeMix);
#else
            float lobe = lobe0;
#endif
            spec += F_Schlick(f0, VdotH) * lobe * NdotL * Lc * specOcc;
        }
    }
    // hemisphere ambient: AO on diffuse, specular occlusion (AO x cavity) on reflections
    diffuse += hemisphere(N) * ao;
    vec3 R = reflect(-V, N);
    vec2 ab = envBrdf(NdotV, r0);
    spec += hemisphere(R) * (f0 * ab.x + ab.y) * specularOcclusion(NdotV, ao, r0) * specOcc;

    // alpha = scatter width / 0.025 m for the separable SSSS pass (0 = no scattering)
    float sss = 0.0;
#ifdef FEATURE_SSS
    sss = skin ? clamp(scatter.w * (1.0 - 0.6 * zombie.x) * headCenter.w / 0.025, 0.0, 1.0) : 0.0;
#endif
    oDiffuse = vec4(diffuse * albedo, sss);
    oSpecular = vec4(spec, 1.0);
    oNormal = vec4(N * 0.5 + 0.5, 1.0);
}
