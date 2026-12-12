
out vec4 FragColor;
void main() {
    float depth = texture(uGDepth, vUV).r;
    if (depth >= 0.99999) {
        // background: procedural weather sky (Effect::Sky), else sky cubemap/gradient
        // + HDR sun disk (bloom source)
        vec4 fp = uInvViewProj * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
        vec3 ray = normalize(fp.xyz / fp.w - uCamPos);
        vec3 sky;
        if (uSkyEnabled == 1) {
            sky = proceduralSky(ray);
        } else if (uAtmEnabled == 1) {
            // P3: physical sky without the weather sky (no clouds / moon / stars)
            // (uSunColor comes from the sun light, already tinted by the atmosphere)
            sky = atmSky(ray) + uSunColor * smoothstep(uSunCos, 1.0, dot(ray, uSunDir));
        } else {
            sky = (uUseSkyCube == 1) ? texture(uSkyCube, ray).rgb
                                      : mix(uSkyBottom, uSkyTop, clamp(vUV.y, 0.0, 1.0));
            sky += uSunColor * smoothstep(uSunCos, 1.0, dot(ray, uSunDir));
        }
        FragColor = vec4(sky, 1.0);
        return;
    }
    vec4 ndc = vec4(vUV * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    vec4 wp = uInvViewProj * ndc;
    vec3 worldPos = wp.xyz / wp.w;
    vec3 N = normalize(texture(uGNormal, vUV).rgb * 2.0 - 1.0);
    vec3 albedo = texture(uGAlbedo, vUV).rgb;
    vec4 emTag = texture(uGEmissive, vUV);
    vec3 emissive = emTag.rgb;
    // P6: hair / cloth pixels carry their shading model in the emissive alpha (never emissive)
    if (emTag.a < -1.5) {
        emissive = vec3(0.0);
        if (uClothShadingEnabled == 1) gShadeModel = 2;
    } else if (emTag.a < -0.5) {
        emissive = vec3(0.0);
        if (uHairShadingEnabled == 1 && dot(emTag.rgb, emTag.rgb) > 1e-6) {
            gShadeModel = 1;
            gHairT = normalize(emTag.rgb);
        }
    }
    vec4 pbr = texture(uGPbr, vUV);
    vec3 V = normalize(uCamPos - worldPos);
    // G22: wetness/rain film modulates albedo + roughness before shading
    // the G-buffer stores the material ID byte-wise normalized (RGBA8, id / 255): decode the
    // low byte (IDs 0..255) -- comparing the raw .r against 4.5 etc. never matched before
    float matIdF = floor(texture(uGMatId, vUV).r * 255.0 + 0.5);
    // G15/G31: multiply the material AO with the screen-space AO factor (HBAO preferred when on)
    float ssao = (uHbaoEnabled == 1) ? texture(uHbao, vUV).r
                                     : ((uSsaoEnabled == 1) ? texture(uSsao, vUV).r : 1.0);
    // P2: terrain material layers, then wear on everything else (before the rain film)
    applyTerrainLayers(albedo, pbr.g, N, worldPos, matIdF);
    applySurfaceWear(albedo, pbr.g, vUV, worldPos, N, pbr.b * ssao, matIdF);
    applyWetness(albedo, pbr.g, worldPos, N, matIdF);
    // G31: building weathering (moss / soil splash stain / rain streaks / plaster chips)
    applyWeathering(albedo, pbr.g, worldPos, N, matIdF);
    // G38: bridge waterline (wet dark algae band just above the water level, matId 10)
    applyBridgeWaterline(albedo, pbr.g, worldPos, matIdF);
    // G33: per-item subsurface factor rides in gPbr.a
    float sss = (uSssEnabled == 1) ? pbr.a : 0.0;
    vec3 lit = shade(albedo, pbr.r, pbr.g, pbr.b * ssao, sss, N, worldPos, V) + emissive;
    if (uAtmEnabled == 1) lit = atmAerial(lit, worldPos); // P3 aerial perspective
    if (uFogDensity > 0.0) {
        float d = length(worldPos - uCamPos);
        lit = mix(lit, uFogColor, 1.0 - exp(-uFogDensity * d));
    }
    FragColor = vec4(lit, 1.0);
}
