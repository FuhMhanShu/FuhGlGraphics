
// rendering 2.0 lighting quality (DeferredRenderer::LightingParams)
uniform int uMultiScatter;
uniform int uSpecOcclusion;
uniform int uHemiAmbient;
uniform float uHemiGround;
uniform float uMinRoughness;
// analytic split-sum DFG (Karis 2014 mobile fit): x = F0 scale, y = bias; works without the LUT
vec2 dfgApprox(float ndotv, float roughness) {
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * ndotv)) * r.x + r.y;
    return vec2(-1.04, 1.04) * a004 + r.zw;
}
// multiple-scattering energy compensation (Fdez-Aguera 2019): 1 + F0 (1 / E_ss - 1)
vec3 energyCompensation(vec3 F0, vec2 dfg) {
    if (uMultiScatter == 0) return vec3(1.0);
    return 1.0 + F0 * (1.0 / max(dfg.x + dfg.y, 1e-3) - 1.0);
}
// specular occlusion from AO (Lagarde & de Rousiers 2014)
float specularOcclusion(float ndotv, float ao, float roughness) {
    if (uSpecOcclusion == 0) return ao;
    return clamp(pow(ndotv + ao, exp2(-16.0 * roughness - 1.0)) - 1.0 + ao, 0.0, 1.0);
}
// G33 subsurface scattering (Effect::Subsurface): wrap diffuse + backlit translucency
uniform int uSssEnabled;
uniform float uSssDistortion; // how much the "light through the object" shifts toward the normal
uniform float uSssPower;      // translucency pow
uniform float uSssScale;      // translucency intensity
uniform float uSssThickness;  // effective object thickness (scales the translucency term)
float distributionGGX(float ndoth, float roughness) {
    float a2 = roughness * roughness * roughness * roughness;
    float d = ndoth * ndoth * (a2 - 1.0) + 1.0;
    return a2 / max(3.14159265 * d * d, 1e-7);
}
float geometrySmith(float ndotv, float ndotl, float roughness) {
    float r = roughness + 1.0;
    float k = r * r / 8.0;
    return (ndotv / max(ndotv * (1.0 - k) + k, 1e-7)) * (ndotl / max(ndotl * (1.0 - k) + k, 1e-7));
}
vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}
vec3 fresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness) {
    return F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}
void lightVector(int i, vec3 worldPos, out vec3 L, out float atten) {
    int t = int(lightDirType[i].w + 0.5);
    if (t == 1) { // directional
        L = normalize(-lightDirType[i].xyz);
        atten = lightPosIntensity[i].w;
    } else {
        vec3 toL = lightPosIntensity[i].xyz - worldPos;
        float d = length(toL);
        L = toL / max(d, 1e-5);
        vec4 pa = lightParams0[i];
        atten = lightPosIntensity[i].w / max(pa.x + pa.y * d + pa.z * d * d, 1e-5);
        if (pa.w > 0.0) atten *= clamp(1.0 - pow(clamp(d / pa.w, 0.0, 1.0), 4.0), 0.0, 1.0);
        if (t == 2) { // spot
            float c = dot(-L, normalize(lightDirType[i].xyz));
            atten *= smoothstep(lightParams1[i].y, lightParams1[i].x, c);
        }
    }
}
// legacy 3x3 PCF (bit-identical to the pre-kit behavior, ShadowFilter::Pcf3x3)
float pcf2D(vec2 uv, float z, float bias, sampler2D map) {
    vec2 texel = 1.0 / vec2(textureSize(map, 0));
    float sum = 0.0;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y) {
            float d = texture(map, uv + vec2(float(x), float(y)) * texel).r;
            sum += (z - bias <= d) ? 1.0 : 0.0;
        }
    return sum / 9.0;
}
float pcfArray(vec2 uv, float z, float bias, int layer) {
    vec2 texel = 1.0 / vec2(textureSize(uShadowMapArray, 0).xy);
    float sum = 0.0;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y) {
            float d = texture(uShadowMapArray, vec3(uv + vec2(float(x), float(y)) * texel, float(layer))).r;
            sum += (z - bias <= d) ? 1.0 : 0.0;
        }
    return sum / 9.0;
}
// PCSS on a 2D-array layer (kit provides the 2D variant; the array variant is this wrapper)
float pcssBlockerArray(sampler2DArray map, vec2 uv, float z, float bias, float searchTexels, int layer,
                       int taps, float rotation) {
    vec2 texel = 1.0 / vec2(textureSize(map, 0).xy);
    float sum = 0.0, cnt = 0.0;
    for (int i = 0; i < taps; ++i) {
        vec2 off = shadowPoissonTap(i, taps, rotation) * searchTexels * texel;
        float d = texture(map, vec3(uv + off, float(layer))).r;
        if (z - bias > d) { sum += d; cnt += 1.0; }
    }
    return cnt > 0.0 ? sum / cnt : z;
}
float pcssArray(sampler2DArray map, vec2 uv, float z, float bias, float lightSize, float worldWidth,
                int layer, int blockerTaps, int filterTaps, float rotation) {
    float mapSize = float(textureSize(map, 0).x);
    float searchTexels = clamp(lightSize / max(worldWidth, 1e-6) * mapSize, 1.0, 64.0);
    float blocker = pcssBlockerArray(map, uv, z, bias, searchTexels, layer, blockerTaps, rotation);
    float penumbraTexels = searchTexels * (z - blocker) / max(blocker, 1e-4);
    return pcfPoissonArray(map, uv, z, bias, clamp(penumbraTexels, 1.0, 64.0), layer, filterTaps, rotation);
}
// one filter mode applied to one cascade layer / the single 2D map
float filterArray(vec3 p, float bias, int layer) {
    if (uShadowFilterMode == 3) return vsmArray2D(uShadowMomentsArray, p.xy, p.z, uMinVariance, layer);
    if (uShadowFilterMode == 2)
        return pcssArray(uShadowMapArray, p.xy, p.z, bias, uLightSize, uShadowWorldWidth, layer, 8, 12, uShadowRotation);
    if (uShadowFilterMode == 1)
        return pcfPoissonArray(uShadowMapArray, p.xy, p.z, bias, uPcfRadius, layer, 12, uShadowRotation);
    return pcfArray(p.xy, p.z, bias, layer);
}
float filter2D(vec3 p, float bias) {
#ifndef FEW_SAMPLERS
    if (uShadowFilterMode == 3) return vsm2D(uShadowMoments, p.xy, p.z, uMinVariance);
#endif
    if (uShadowFilterMode == 2)
        return pcss2D(uShadowMap, p.xy, p.z, bias, uLightSize, uShadowWorldWidth, 8, 12, uShadowRotation);
    if (uShadowFilterMode == 1)
        return pcfPoisson2D(uShadowMap, p.xy, p.z, bias, uPcfRadius, 12, uShadowRotation);
    return pcf2D(p.xy, p.z, bias, uShadowMap);
}
// shadow factor of the shadow light, using the F45 kit functions (shadow_glsl.hpp kSkFuncs)
float shadowFactor(vec3 worldPos, vec3 N, vec3 L) {
    float bias = shadowBiasSlope(N, L, 0.0015, 0.0004);
    vec3 wp = shadowWorldPos(worldPos, N, uNormalOffset);
    if (uShadowMode == 1) {
        float viewDepth = -(uView * vec4(wp, 1.0)).z;
        int c = cascadeSelect(viewDepth);
        vec3 p = shadowNdc(uLightVPs[c], wp);
        if (!shadowInBounds(p)) return 1.0;
        float sh = filterArray(p, bias, c);
        if (uShadowBlend > 0.0 && c < uCascadeCount - 1) {
            float span = max(uCascadeSplits[c + 1] - uCascadeSplits[c], 1e-6);
            float t = clamp((viewDepth - (uCascadeSplits[c + 1] - uShadowBlend * span)) /
                                max(uShadowBlend * span, 1e-6), 0.0, 1.0);
            if (t > 0.0) {
                vec3 p2 = shadowNdc(uLightVPs[c + 1], wp);
                if (shadowInBounds(p2)) sh = mix(sh, filterArray(p2, bias, c + 1), t);
            }
        }
        return sh;
    }
    vec3 p = shadowNdc(uLightVP, wp);
    if (!shadowInBounds(p)) return 1.0;
    return filter2D(p, bias);
}
#ifdef FEW_SAMPLERS
float pointShadowFactor(vec3 worldPos, vec3 N, vec3 L) { return 1.0; } // lamp shadows cover point lights
#else
// point-light cube shadow, PCF. The cube holds the hardware (perspective) depth of each 90-degree
// face, so the comparison is done in linear view depth along the face axis: the stored value is
// linearized with the face's near/far, the fragment's depth is its distance along the same axis.
// (The kit's cubeShadow compares radial distance / far against that raw depth and never shadows.)
float pointCubeShadow(vec3 wp, float bias) {
    vec3 dir = wp - uLightPos;
    vec3 ad = abs(dir);
    if (max(ad.x, max(ad.y, ad.z)) > uShadowFar) return 1.0;
    vec3 up = abs(dir.y) < 0.99 * length(dir) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 a = normalize(cross(dir, up));
    vec3 b = cross(dir, a);
    float n = uShadowNear, f = uShadowFar;
    float sum = 0.0;
    for (int i = 0; i < 8; ++i) {
        vec2 t = shadowPoissonTap(i, 8, 0.7) * uPointShadowRadius;
        vec3 d2 = normalize(dir + a * t.x + b * t.y);
        vec3 a2 = abs(d2);
        float ref = (a2.x >= a2.y && a2.x >= a2.z) ? ad.x : ((a2.y >= a2.z) ? ad.y : ad.z);
        float st = texture(uShadowCube, d2).r;
        float lin = 2.0 * n * f / (f + n - (st * 2.0 - 1.0) * (f - n));
        sum += (ref - bias * f * 0.25 <= lin) ? 1.0 : 0.0;
    }
    return sum / 8.0;
}
// point-light cube shadow (VSM moments from the kit, PCF above)
float pointShadowFactor(vec3 worldPos, vec3 N, vec3 L) {
    float bias = shadowBiasSlope(N, L, 0.002, 0.0005);
    vec3 wp = shadowWorldPos(worldPos, N, uNormalOffset);
    if (uShadowFilterMode == 3)
        return cubeShadowMoments(uShadowCubeMoments, wp, uLightPos, uShadowFar, uMinVariance);
    return pointCubeShadow(wp, bias);
}
#endif
// Shadow of one of several lamps: picks the layer of the cube face the point lies in (same axes as a
// cube map) and compares linear depth along that axis.
float lampShadow(int k, vec3 wp, vec3 N, vec3 L) {
    vec4 at = uLampShadowAt[k];
    vec3 dir = wp + N * 0.06 - at.xyz;
    vec3 ad = abs(dir);
    float major = max(ad.x, max(ad.y, ad.z));
    if (major >= at.w || major < uLampShadowNear) return 1.0;
    float face;
    vec2 uv;
    if (ad.x >= ad.y && ad.x >= ad.z) { face = dir.x > 0.0 ? 0.0 : 1.0; uv = vec2(dir.x > 0.0 ? -dir.z : dir.z, -dir.y); }
    else if (ad.y >= ad.z) { face = dir.y > 0.0 ? 2.0 : 3.0; uv = vec2(dir.x, dir.y > 0.0 ? dir.z : -dir.z); }
    else { face = dir.z > 0.0 ? 4.0 : 5.0; uv = vec2(dir.z > 0.0 ? dir.x : -dir.x, -dir.y); }
    uv = uv / major * 0.5 + 0.5;
    float n = uLampShadowNear, f = at.w;
    float bias = 0.04 + major * 0.012 * (1.0 + 2.0 * (1.0 - clamp(dot(N, L), 0.0, 1.0)));
    float turn = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453) * 6.2831853;
    float sum = 0.0;
    for (int i = 0; i < 6; ++i) {
        vec2 t = shadowPoissonTap(i, 6, turn) * uLampShadowSoft;
        float st = texture(uShadowMomentsArray, vec3(clamp(uv + t, 0.002, 0.998), uLampShadowSlot[k].y + face)).r;
        float lin = 2.0 * n * f / (f + n - (st * 2.0 - 1.0) * (f - n));
        sum += major - bias <= lin ? 1.0 : 0.0;
    }
    return sum / 6.0;
}
vec3 pbrDirect(vec3 albedo, float metallic, float roughness, vec3 N, vec3 V, vec3 L, vec3 radiance) {
    vec3 H = normalize(L + V);
    float ndotl = max(dot(N, L), 0.0);
    float ndotv = max(dot(N, V), 0.0);
    float ndoth = max(dot(N, H), 0.0);
    float hdotv = max(dot(H, V), 0.0);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    vec3 F = fresnelSchlick(hdotv, F0);
    vec3 spec = (distributionGGX(ndoth, roughness) * geometrySmith(ndotv, ndotl, roughness) * F) /
                max(4.0 * ndotv * ndotl, 1e-4);
    spec *= energyCompensation(F0, dfgApprox(ndotv, roughness));
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    return (kD * albedo + spec) * radiance * ndotl;
}
// P6 cloth: wrapped diffuse + damped GGX + Charlie sheen (hair_cloth.glsl)
vec3 clothDirect(vec3 albedo, float roughness, vec3 N, vec3 V, vec3 L, vec3 radiance) {
    float ndotl = dot(N, L);
    float ndotv = max(dot(N, V), 0.0);
    vec3 diff = albedo * clothWrap(ndotl, uClothParams.w);
    vec3 spec = vec3(0.0);
    if (ndotl > 0.0) {
        vec3 H = normalize(L + V);
        vec3 F = fresnelSchlick(max(dot(H, V), 0.0), vec3(0.04));
        spec = distributionGGX(max(dot(N, H), 0.0), roughness) * geometrySmith(ndotv, ndotl, roughness) * F /
               max(4.0 * ndotv * ndotl, 1e-4) * ndotl * uClothSpecular;
    }
    vec3 sheen = clothSheenColor(albedo) * clothSheen(N, L, V, uClothParams.y);
    return (diff + spec + sheen) * radiance;
}
vec3 pbrAmbient(vec3 albedo, float metallic, float roughness, float ao, vec3 N, vec3 V, vec3 worldPos) {
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    vec3 F = fresnelSchlickRoughness(max(dot(N, V), 0.0), F0, roughness);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    vec3 spec = vec3(0.0);
    vec3 diff;
    float ndotv = max(dot(N, V), 0.0);
    float specAO = specularOcclusion(ndotv, ao, roughness);
    if (uEnvEnabled == 1) {
        vec3 irradiance = texture(uIrradianceMap, N).rgb;
        vec3 R = reflect(-V, N);
        vec3 prefiltered = textureLod(uPrefilterMap, R, roughness * uPrefilterMaxLod).rgb;
        vec2 brdf = texture(uBrdfLut, vec2(ndotv, roughness)).rg;
        spec = prefiltered * (F * brdf.x + vec3(brdf.y)) * energyCompensation(F0, brdf) * specAO * uEnvIntensity;
        diff = kD * irradiance * albedo * ao * uEnvIntensity;
    } else if (uHemiAmbient == 1) {
        // sky above, darker ground bounce below; normalized so the mean over all normals
        // equals the flat ambient (same overall brightness as before)
        float norm = 2.0 / (1.0 + uHemiGround);
        vec3 sky = uAmbient * norm, ground = uAmbient * (uHemiGround * norm);
        diff = kD * albedo * mix(ground, sky, N.y * 0.5 + 0.5) * ao;
        vec3 R = reflect(-V, N);
        // glossy reflections sharpen toward the reflected direction, rough ones see the average
        vec3 env = mix(mix(ground, sky, R.y * 0.5 + 0.5), uAmbient, roughness);
        vec2 dfg = dfgApprox(ndotv, roughness);
        spec = env * (F0 * dfg.x + dfg.y) * energyCompensation(F0, dfg) * specAO;
    } else {
        diff = albedo * uAmbient * ao;
    }
    if (uProbesEnabled == 1) {
        // G7: diffuse indirect from the SH probe grid replaces the diffuse ambient
        // (IBL keeps its specular part); diffuse outgoing = albedo/pi * E(n)
        diff = kD * albedo * (probeIrradiance(worldPos, N) * 0.31830989) * ao * uProbeStrength;
    }
    return diff + spec;
}
// P7 voxel GI on top of the ambient term: the voxel occlusion darkens the ambient / sky light,
// the diffuse cones add the bounce light, an optional glossy cone adds indirect reflections
vec3 applyVoxelGi(vec3 acc, vec3 albedo, float metallic, float roughness, float ao, vec3 N, vec3 V, vec3 worldPos) {
    if (uVxEnabled != 1) return acc;
    float f = vxFade(worldPos);
    if (f <= 0.0) return acc;
    vec3 p = worldPos + N * (uVxParams.x * uVxParams.w);
    vec4 gi = vxDiffuse(p, N);
    float vis = 1.0 - clamp(gi.a * uVxShade.y, 0.0, 1.0);
    vec3 add = albedo * (1.0 - metallic) * gi.rgb * 0.31830989 * uVxShade.x * ao;
    if (uVxShade.z > 0.0 && roughness < 0.85) {
        vec3 R = reflect(-V, N);
        float tanHalf = clamp(roughness * roughness * 1.5, 0.04, 0.6);
        vec4 s = vxCone(p, R, tanHalf, uVxParams.z * 1.5);
        vec3 F0 = mix(vec3(0.04), albedo, metallic);
        vec3 F = fresnelSchlickRoughness(max(dot(N, V), 0.0), F0, roughness);
        add += s.rgb * F * (uVxShade.z * (1.0 - roughness) * ao);
    }
    return mix(acc, acc * vis + add, f);
}
// light data variant of lightVector (clustered path reads the light from textures)
void lightVectorData(vec4 pI, vec4 dT, vec4 p0, vec4 p1, vec3 worldPos, out vec3 L, out float atten) {
    int t = int(dT.w + 0.5);
    if (t == 1) { // directional
        L = normalize(-dT.xyz);
        atten = pI.w;
    } else {
        vec3 toL = pI.xyz - worldPos;
        float d = length(toL);
        L = toL / max(d, 1e-5);
        atten = pI.w / max(p0.x + p0.y * d + p0.z * d * d, 1e-5);
        if (p0.w > 0.0) atten *= clamp(1.0 - pow(clamp(d / p0.w, 0.0, 1.0), 4.0), 0.0, 1.0);
        if (t == 2) { // spot
            float c = dot(-L, normalize(dT.xyz));
            atten *= smoothstep(p1.y, p1.x, c);
        }
    }
}
// one light's contribution (shared by the UBO loop and the clustered loop)
vec3 lightContribution(int i, vec3 L, float atten, vec3 lcol, vec3 albedo, float metallic, float roughness,
                       float sss, vec3 N, vec3 worldPos, vec3 V) {
    float sh = 1.0;
    if (uShadowEnabled == 1 && i == uShadowLightIndex)
        sh = mix(1.0, shadowFactor(worldPos, N, L), uShadowStrength);
    if (uPointShadows == 1 && i == uPointShadowLightIndex)
        sh *= mix(1.0, pointShadowFactor(worldPos, N, L), uPointShadowStrength);
    for (int k = 0; k < uLampShadows && k < 8; ++k)
        if (int(uLampShadowSlot[k].x + 0.5) == i) {
            if (atten * max(lcol.r, max(lcol.g, lcol.b)) > 1e-4)
                sh *= mix(1.0, lampShadow(k, worldPos, N, L), uLampShadowSlot[k].z);
            break;
        }
    if (uContactShadows == 1 && i == uShadowLightIndex) {
        vec3 viewPos = (uView * vec4(worldPos, 1.0)).xyz;
        vec3 dirView = normalize((uView * vec4(L, 0.0)).xyz);
        float jitter = fract(dot(gl_FragCoord.xy, vec2(0.5, 0.25)));
        float cs = contactShadow(viewPos, dirView, uContactShadowMaxDist, uContactShadowThickness,
                                 uContactShadowSteps, jitter);
        sh *= mix(1.0, cs, uContactShadowStrength);
    }
    if (uCloudShadowsEnabled == 1 && dot(L, uSunDir) > 0.999) sh *= cloudShadow(worldPos, L); // P3
    vec3 direct;
    if (gShadeModel == 1) direct = hairBsdf(gHairT, L, V, albedo) * lcol * atten * sh;      // P6 hair
    else if (gShadeModel == 2) direct = clothDirect(albedo, roughness, N, V, L, lcol * atten) * sh; // P6 cloth
    else direct = pbrDirect(albedo, metallic, roughness, N, V, L, lcol * atten) * sh;
    if (sss > 0.0 && gShadeModel == 0) {
        // G33 thin-object SSS: wrapped diffuse (light bleeding around the terminator) +
        // backlit translucency (light seen through the object against the view)
        float wrap = 0.5;
        float ndlW = clamp((dot(N, L) + wrap) / (1.0 + wrap), 0.0, 1.0);
        vec3 Hv = normalize(L + N * uSssDistortion);
        float trans = pow(clamp(dot(V, -Hv), 0.0, 1.0), uSssPower) * uSssScale;
        direct += albedo * lcol * atten * sh * sss * (1.0 - metallic) *
                  (ndlW * ndlW * 0.5 + trans * uSssThickness);
    }
    return direct;
}
vec3 shade(vec3 albedo, float metallic, float roughness, float ao, float sss, vec3 N, vec3 worldPos, vec3 V) {
    roughness = max(roughness, uMinRoughness);
    vec3 acc;
    if (gShadeModel == 1) {
        // P6 hair: diffuse ambient only (the fibre lobes come from the lights), scatter-weighted
        acc = pbrAmbient(albedo, 0.0, 1.0, ao, N, V, worldPos) * (0.55 + 0.45 * uHairScatter);
    } else if (gShadeModel == 2) {
        // P6 cloth: ambient + a grazing sheen rim from the ambient light level
        acc = pbrAmbient(albedo, 0.0, max(roughness, 0.6), ao, N, V, worldPos);
        float rim = pow(1.0 - max(dot(N, V), 0.0), 3.0);
        acc += clothSheenColor(albedo) * pbrAmbient(vec3(1.0), 0.0, 1.0, ao, N, V, worldPos) * (0.3 * rim);
    } else {
        acc = pbrAmbient(albedo, metallic, roughness, ao, N, V, worldPos);
    }
    acc = applyVoxelGi(acc, albedo, gShadeModel == 0 ? metallic : 0.0, roughness, ao, N, V, worldPos); // P7
    if (uClustered == 1) {
        // P4: globals (directional / unbounded) + the lights of this pixel's cluster
        float depth = max(-dot(uClViewZ, vec4(worldPos, 1.0)), 0.0);
        int slice = 0;
        if (depth > uClZNear) slice = min(uClSlices - 1, int(log(depth / uClZNear) / uClLogRatio * float(uClSlices)));
        ivec2 tile = ivec2(gl_FragCoord.xy) / uClTilePx;
        vec4 tb = clTable(tile.x + tile.y * uClNx, slice, uClCells);
        int offset = int(tb.x + 0.5);
        int total = uClGlobalCount + int(tb.y + 0.5);
        for (int k = 0; k < total; ++k) {
            int e = k < uClGlobalCount ? k : offset + (k - uClGlobalCount);
            int tx = e >> 2;
            vec4 ent = clIndex(tx);
            int i = int(ent[e & 3] + 0.5);
            vec4 pI = clLight(i, 0);
            vec4 col = clLight(i, 1);
            vec4 dT = clLight(i, 2);
            vec4 p0 = clLight(i, 3);
            vec4 p1 = clLight(i, 4);
            vec3 L;
            float atten;
            lightVectorData(pI, dT, p0, p1, worldPos, L, atten);
            acc += lightContribution(i, L, atten, col.rgb, albedo, metallic, roughness, sss, N, worldPos, V);
        }
        return acc;
    }
    for (int i = 0; i < uLightCount && i < 64; ++i) {
        vec3 L;
        float atten;
        lightVector(i, worldPos, L, atten);
        acc += lightContribution(i, L, atten, lightColor[i].rgb, albedo, metallic, roughness, sss, N, worldPos, V);
    }
    return acc;
}
