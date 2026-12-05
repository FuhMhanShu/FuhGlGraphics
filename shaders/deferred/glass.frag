#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;
uniform sampler2D uSceneHdr;   // unit 0: opaque lit scene (refraction source)
uniform sampler2D uGDepth;     // unit 1
uniform samplerCube uSkyCube;  // unit 16
uniform int uUseSkyCube;
uniform vec3 uSkyTop;
uniform vec3 uSkyBottom;
uniform vec3 uAmbient;         // ambient light reflected by frosted glass
uniform mat4 uViewProj;        // jittered (depth test, same as the G-buffer)
uniform mat4 uViewProjPlain;   // un-jittered (re-projection of refracted rays)
uniform mat4 uInvViewProj;
uniform vec3 uCamPos;
uniform vec2 uResolution;
uniform vec3 uIor;             // per-channel IOR (R 650, G 550, B 450 nm)
uniform int uSolid;
uniform float uThickness;
uniform vec3 uCenter;          // object center (solid bodies: back-surface normal estimate)
uniform vec3 uSigma;           // Beer-Lambert absorption coefficients 1/m
uniform float uRoughness;
uniform vec3 uTint;
uniform vec3 uEmissive;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform int uLightCount;
uniform vec3 uLightPos[8];
uniform vec3 uLightCol[8];     // color * intensity
// P4: clustered light lists (same textures / layout as the lighting pass, see deferred_glsl.hpp)
uniform int uClustered;        // 1 = point/spot lights of this pixel's cluster instead of the first 8
uniform sampler2D uClLights;
uniform sampler2D uClTable;
uniform sampler2D uClIndex;
uniform int uClNx;
uniform int uClTilePx;
uniform int uClSlices;
uniform int uClGlobalCount;
uniform float uClZNear;
uniform float uClLogRatio;
uniform vec4 uClViewZ;
out vec4 FragColor;

float fresnelDielectric(float cosI, float eta) {
    cosI = clamp(abs(cosI), 0.0, 1.0);
    float sinT2 = (1.0 - cosI * cosI) / (eta * eta);
    if (sinT2 >= 1.0) return 1.0;
    float cosT = sqrt(1.0 - sinT2);
    float rs = (cosI - eta * cosT) / (cosI + eta * cosT);
    float rp = (eta * cosI - cosT) / (eta * cosI + cosT);
    return 0.5 * (rs * rs + rp * rp);
}
vec2 project(vec3 p) {
    vec4 c = uViewProjPlain * vec4(p, 1.0);
    return c.xy / max(c.w, 1e-5) * 0.5 + 0.5;
}
float ggx(float NdotH, float a) {
    float a2 = a * a;
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / (3.14159265 * d * d);
}
void main() {
    vec2 uv = gl_FragCoord.xy / uResolution;
    float sceneDepth = texture(uGDepth, uv).r;
    bool hasScene = sceneDepth < 0.99999;
    vec4 swp = uInvViewProj * vec4(uv * 2.0 - 1.0, sceneDepth * 2.0 - 1.0, 1.0);
    vec3 sceneWorld = swp.xyz / swp.w;
    vec4 gc = uViewProj * vec4(vWorldPos, 1.0);
    float gDepthTex = gc.z / max(gc.w, 1e-6) * 0.5 + 0.5;
    if (hasScene && gDepthTex > sceneDepth + 0.00005) discard; // opaque geometry in front
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 N = normalize(vNormal);
    // culling by the interpolated normal (independent of the mesh winding): only the
    // surface facing the camera is shaded, the far side is accounted for by the path length
    if (dot(N, V) < -0.02) discard;
    if (dot(N, V) < 0.0) N = normalize(N + V * (0.01 - dot(N, V)));
    float cosI = max(dot(N, V), 1e-3);
    float dGlass = length(vWorldPos - uCamPos);
    float behind = hasScene ? max(length(sceneWorld - uCamPos) - dGlass, 0.0) : 40.0;
    // --- transmission per wavelength band (dispersion) ---
    vec3 trans;
    float pathLen = 0.0;
    float blurR = uRoughness * 0.045;
    for (int c = 0; c < 3; ++c) {
        float ior = uIor[c];
        vec3 T = refract(-V, N, 1.0 / ior);
        float cosT = max(dot(T, -N), 0.05);
        float inside;
        vec3 dirOut;
        if (uSolid == 1) {
            // solid convex body: chord through a sphere of diameter uThickness around the
            // object center (exact for balls, a good estimate for convex blobs), then the
            // second refraction at the back surface (normal from the center) -> real lens
            // imaging: a crystal ball shows the scene behind it upside down
            float chord = 2.0 * dot(uCenter - vWorldPos, T);
            inside = clamp(chord, 0.002, uThickness * 1.2);
            vec3 exitP0 = vWorldPos + T * inside;
            vec3 Nb = normalize(exitP0 - uCenter);
            dirOut = refract(T, -Nb, ior);
            if (dot(dirOut, dirOut) < 1e-6) dirOut = reflect(T, -Nb); // total internal reflection
        } else {
            inside = uThickness * 2.0 / cosT; // thin shell: front + back wall
            dirOut = -V;                      // flat panes exit parallel to the entry ray
        }
        pathLen += inside / 3.0;
        vec3 exitP = vWorldPos + T * inside;
        vec2 suv = clamp(project(exitP + dirOut * behind), vec2(0.001), vec2(0.999));
        float acc = 0.0, w = 0.0;
        // frosted glass: disk blur of the transmitted image
        for (int i = 0; i < 8; ++i) {
            float a = float(i) * 2.39996 + 0.7;
            float r = sqrt((float(i) + 0.5) / 8.0) * blurR;
            vec2 o = vec2(cos(a), sin(a)) * r * vec2(uResolution.y / uResolution.x, 1.0);
            acc += texture(uSceneHdr, clamp(suv + o, vec2(0.001), vec2(0.999)))[c];
            w += 1.0;
            if (uRoughness < 0.01) break;
        }
        trans[c] = acc / w;
    }
    vec3 absorb = exp(-uSigma * pathLen);
    // --- reflection: sky + screen-space lookup of the lit scene ---
    vec3 R = reflect(-V, N);
    vec3 env = (uUseSkyCube == 1) ? texture(uSkyCube, R).rgb : mix(uSkyBottom, uSkyTop, clamp(R.y * 0.5 + 0.5, 0.0, 1.0));
    env = mix(env, uAmbient, clamp(uRoughness * 2.0, 0.0, 1.0));
    vec2 ruv = project(vWorldPos + R * 1.5);
    if (all(greaterThan(ruv, vec2(0.02))) && all(lessThan(ruv, vec2(0.98)))) {
        float edge = min(min(ruv.x, 1.0 - ruv.x), min(ruv.y, 1.0 - ruv.y));
        env = mix(env, texture(uSceneHdr, ruv).rgb, smoothstep(0.02, 0.12, edge) * 0.8);
    }
    float F = fresnelDielectric(cosI, uIor.g);
    // --- specular highlights of sun + point lights (GGX) ---
    float a = max(uRoughness * uRoughness, 0.0025);
    vec3 spec = vec3(0.0);
    {
        vec3 H = normalize(uSunDir + V);
        float NdotL = max(dot(N, uSunDir), 0.0);
        spec += uSunColor * ggx(max(dot(N, H), 0.0), a) * fresnelDielectric(max(dot(H, V), 0.0), uIor.g) * NdotL * 0.25;
    }
    if (uClustered == 1) {
        float depth = max(-dot(uClViewZ, vec4(vWorldPos, 1.0)), 0.0);
        int slice = 0;
        if (depth > uClZNear) slice = min(uClSlices - 1, int(log(depth / uClZNear) / uClLogRatio * float(uClSlices)));
        ivec2 tile = ivec2(gl_FragCoord.xy) / uClTilePx;
        vec4 tb = texelFetch(uClTable, ivec2(tile.x + tile.y * uClNx, slice), 0);
        int offset = int(tb.x + 0.5);
        int total = uClGlobalCount + int(tb.y + 0.5);
        for (int k = 0; k < total; ++k) {
            int e = k < uClGlobalCount ? k : offset + (k - uClGlobalCount);
            int tx = e >> 2;
            vec4 ent = texelFetch(uClIndex, ivec2(tx & 1023, tx >> 10), 0);
            int li = int(ent[e & 3] + 0.5);
            vec4 pI = texelFetch(uClLights, ivec2(0, li), 0);
            vec4 col = texelFetch(uClLights, ivec2(1, li), 0);
            vec4 dT = texelFetch(uClLights, ivec2(2, li), 0);
            vec4 p0 = texelFetch(uClLights, ivec2(3, li), 0);
            vec4 p1 = texelFetch(uClLights, ivec2(4, li), 0);
            int t = int(dT.w + 0.5);
            if (t == 1) continue; // directional: the sun term above covers it
            vec3 Lv = pI.xyz - vWorldPos;
            float dist = length(Lv);
            vec3 L = Lv / max(dist, 1e-4);
            float att = pI.w / max(p0.x + p0.y * dist + p0.z * dist * dist, 1e-5);
            if (p0.w > 0.0) att *= clamp(1.0 - pow(clamp(dist / p0.w, 0.0, 1.0), 4.0), 0.0, 1.0);
            if (t == 2) att *= smoothstep(p1.y, p1.x, dot(-L, normalize(dT.xyz)));
            vec3 H = normalize(L + V);
            float NdotL = max(dot(N, L), 0.0);
            spec += col.rgb * att * ggx(max(dot(N, H), 0.0), a) * fresnelDielectric(max(dot(H, V), 0.0), uIor.g) * NdotL * 0.25;
        }
    } else
    for (int i = 0; i < 8; ++i) {
        if (i >= uLightCount) break;
        vec3 Lv = uLightPos[i] - vWorldPos;
        float dist = length(Lv);
        vec3 L = Lv / max(dist, 1e-4);
        vec3 H = normalize(L + V);
        float NdotL = max(dot(N, L), 0.0);
        float att = 1.0 / (1.0 + 0.35 * dist + 0.12 * dist * dist);
        spec += uLightCol[i] * att * ggx(max(dot(N, H), 0.0), a) * fresnelDielectric(max(dot(H, V), 0.0), uIor.g) * NdotL * 0.25;
    }
    spec = min(spec, vec3(60.0));
    vec3 col = trans * absorb * (1.0 - F) + env * F * uTint + spec * uTint + uEmissive;
    FragColor = vec4(col, 1.0);
}
