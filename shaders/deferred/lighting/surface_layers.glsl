// P2 terrain layers (Effect::TerrainLayers) + surface wear (Effect::SurfaceWear) in the lighting
// pass. CPU twins + settings: render/surface_layers.hpp. Needs wetNoise()/uWetSim from
// lighting/wetness.glsl (included before this file).

// --- terrain layers -----------------------------------------------------------------------
uniform int uTerrainLayersEnabled;
uniform float uTlMatId;
uniform vec3 uTlGrass;   // linear
uniform vec3 uTlDirt;
uniform vec3 uTlRock;
uniform vec3 uTlMud;
uniform vec4 uTlRough;   // grass, dirt, rock, mud
uniform float uTlScale;
uniform vec2 uTlRockSlope;
uniform float uTlMudLevel;
uniform float uTlMudBand;
uniform float uTlDirtAmount;
uniform float uTlBlendDepth;
uniform float uTlDetail;
uniform float uTlBaseTint;
uniform float uTlFadeDist;

float tlNoise(vec2 p) { return wetNoise(p) * 0.65 + wetNoise(p * 2.7 + 17.3) * 0.35; }
// triplanar 2-octave noise (only the planes the normal faces)
float tlTri(vec3 p, vec3 bw, float f, float off) {
    float r = 0.0;
    if (bw.y > 0.01) r += bw.y * tlNoise(p.xz * f + off);
    if (bw.x > 0.01) r += bw.x * tlNoise(p.zy * f + off + 31.0);
    if (bw.z > 0.01) r += bw.z * tlNoise(p.xy * f + off + 57.0);
    return r;
}
// relief height of each layer in [0, 1]: grass tufts, dirt pebbles, rock ridges/cracks, flat mud
vec4 tlHeights(vec3 p, vec3 bw) {
    float s = 1.0 / max(uTlScale, 1e-3);
    float grass = tlTri(p, bw, s * 9.0, 0.0) * 0.8;
    float dirt = tlTri(p, bw, s * 4.0, 11.0);
    float rk = 1.0 - abs(tlTri(p, bw, s * 1.6, 23.0) * 2.0 - 1.0);
    float mud = 0.25 + 0.2 * tlTri(p, bw, s * 1.5, 41.0);
    return vec4(grass, dirt, rk, mud);
}
// CPU twin: terrainLayerWeights()
vec4 tlWeights(float slope, float hMud, float moisture, float n1, float n2) {
    float rock = smoothstep(uTlRockSlope.x, uTlRockSlope.y, slope + (n1 - 0.5) * 0.12);
    float low = uTlMudBand > 1e-4 ? smoothstep(uTlMudBand, 0.0, hMud) : (hMud <= 0.0 ? 1.0 : 0.0);
    float level = 1.0 - smoothstep(0.08, 0.2, slope);
    float mudF = clamp(low * 0.9 + smoothstep(0.62, 0.9, moisture) * 0.55, 0.0, 1.0) * level;
    float dirtF = clamp(smoothstep(0.5, 0.72, n2) * uTlDirtAmount + smoothstep(0.1, 0.24, slope) * 0.75, 0.0, 1.0);
    float rest = (1.0 - rock) * (1.0 - mudF);
    return vec4(rest * (1.0 - dirtF), rest * dirtF, rock, (1.0 - rock) * mudF);
}
// CPU twin: terrainHeightBlend()
vec4 tlBlend(vec4 w, vec4 h) {
    vec4 sc = w + 0.5 * h;
    float m = -1e9;
    if (w.x > 0.0) m = max(m, sc.x);
    if (w.y > 0.0) m = max(m, sc.y);
    if (w.z > 0.0) m = max(m, sc.z);
    if (w.w > 0.0) m = max(m, sc.w);
    vec4 r = max(sc - vec4(m) + vec4(max(uTlBlendDepth, 1e-4)), vec4(0.0)) * clamp(w * 20.0, 0.0, 1.0);
    float sum = r.x + r.y + r.z + r.w;
    return sum > 1e-6 ? r / sum : w;
}
void applyTerrainLayers(inout vec3 albedo, inout float roughness, inout vec3 N, vec3 worldPos, float matId) {
    if (uTerrainLayersEnabled != 1 || abs(matId - uTlMatId) > 0.5) return;
    vec3 bw = pow(abs(N), vec3(4.0));
    bw /= max(bw.x + bw.y + bw.z, 1e-5);
    float sc = max(uTlScale, 1e-3);
    float slope = 1.0 - clamp(N.y, 0.0, 1.0);
    float moisture = wetNoise(worldPos.xz / (sc * 7.0) + 5.0);
    if (uWetSimOn == 1) {
        vec2 suv = (worldPos.xz - uWetSimOriginCell.xy) / (uWetSimOriginCell.z * uWetSimGrid);
        if (suv.x >= 0.0 && suv.x <= 1.0 && suv.y >= 0.0 && suv.y <= 1.0) moisture = texture(uWetSim, suv).r;
    }
    float n1 = wetNoise(worldPos.xz / (sc * 1.7) + 3.1);
    float n2 = wetNoise(worldPos.xz / (sc * 1.1) + 7.7) * 0.7 + wetNoise(worldPos.xz / (sc * 4.0) + 1.3) * 0.3;
    vec4 w = tlWeights(slope, worldPos.y - uTlMudLevel, moisture, n1, n2);
    vec4 h = tlHeights(worldPos, bw);
    vec4 b = tlBlend(w, h);
    float v = tlTri(worldPos, bw, 1.0 / (sc * 0.7), 71.0);
    vec3 layer = (uTlGrass * b.x + uTlDirt * b.y + uTlRock * b.z + uTlMud * b.w) * (0.8 + 0.4 * v);
    // keep a share of the mesh's own large-scale variation (baked vertex colors)
    albedo = mix(layer, sqrt(max(layer * albedo, vec3(0.0))), clamp(uTlBaseTint, 0.0, 1.0));
    roughness = dot(b, uTlRough);
    // detail normal from the blended relief (finite differences along the surface tangents)
    float fade = 1.0 - smoothstep(uTlFadeDist * 0.5, uTlFadeDist, length(worldPos - uCamPos));
    if (uTlDetail > 0.0 && fade > 0.0) {
        vec3 T = normalize(cross(N, abs(N.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
        vec3 B = cross(N, T);
        float e = sc * 0.03;
        float h0 = dot(b, h);
        float h1 = dot(b, tlHeights(worldPos + T * e, bw));
        float h2 = dot(b, tlHeights(worldPos + B * e, bw));
        float amp = uTlDetail * fade * sc * 0.025; // relief depth in world units
        N = normalize(N - (T * (h1 - h0) + B * (h2 - h0)) * (amp / e));
    }
}

// --- surface wear -------------------------------------------------------------------------
uniform int uSurfaceWearEnabled;
uniform uint uSwMask;
uniform float uSwEdge;
uniform float uSwGrime;
uniform float uSwMoss;
uniform float uSwDust;
uniform float uSwRadius;
uniform vec3 uSwGrimeColor;  // linear
uniform vec3 uSwMossColor;
uniform vec3 uSwDustColor;
uniform vec2 uSwTexel;       // 1 / internal resolution
uniform float uSwPixelAngle; // world size of one pixel per unit of distance

vec3 swPos(vec2 uv, out bool sky) {
    float d = texture(uGDepth, uv).r;
    sky = d >= 0.99999;
    vec4 p = uInvViewProj * vec4(uv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}
vec3 swNormal(vec2 uv) { return normalize(texture(uGNormal, uv).rgb * 2.0 - 1.0); }
// one axis of the mean curvature (CPU twin: wearCurvature()); neighbors across a depth
// discontinuity (another object) are replaced by the center sample
float swAxis(vec2 uv, vec2 o, vec3 P, vec3 N, float maxJump) {
    bool skyA, skyB;
    vec3 pA = swPos(uv - o, skyA), pB = swPos(uv + o, skyB);
    bool okA = !skyA && length(pA - P) < maxJump;
    bool okB = !skyB && length(pB - P) < maxJump;
    if (!okA && !okB) return 0.0;
    vec3 nA = okA ? swNormal(uv - o) : N, nB = okB ? swNormal(uv + o) : N;
    if (!okA) pA = P;
    if (!okB) pB = P;
    vec3 dp = pB - pA;
    float l2 = dot(dp, dp);
    return l2 > 1e-12 ? dot(nB - nA, dp) / l2 : 0.0;
}
// CPU twin: surfaceWearMasks()
vec4 swMasks(float curvature, float ao, float ny, float noise) {
    float c = curvature * uSwRadius;
    float edge = clamp(uSwEdge, 0.0, 1.0) * smoothstep(0.06, 0.4, c) * smoothstep(0.25, 0.65, noise + 0.15);
    float grime = clamp(uSwGrime, 0.0, 1.0)
                * clamp(smoothstep(0.06, 0.4, -c) + smoothstep(0.75, 0.35, ao) * 0.8, 0.0, 1.0) * (0.6 + 0.4 * noise);
    float moss = clamp(uSwMoss, 0.0, 1.0) * smoothstep(0.55, 0.9, ny) * smoothstep(0.45, 0.75, noise);
    float dust = clamp(uSwDust, 0.0, 1.0) * smoothstep(0.6, 0.95, ny) * (1.0 - moss);
    return vec4(edge, grime, moss, dust);
}
void applySurfaceWear(inout vec3 albedo, inout float roughness, vec2 uv, vec3 worldPos, vec3 N, float ao, float matId) {
    if (uSurfaceWearEnabled != 1) return;
    int id = int(matId + 0.5);
    if (id < 0 || id >= 32 || ((uSwMask >> uint(id)) & 1u) == 0u) return;
    if (uTerrainLayersEnabled == 1 && abs(matId - uTlMatId) < 0.5) return; // terrain has its own layers
    float dist = length(worldPos - uCamPos);
    float pixel = max(dist * uSwPixelAngle, 1e-5);
    float rPx = clamp(uSwRadius / pixel, 1.0, 6.0);
    float maxJump = max(rPx * pixel * 4.0, uSwRadius * 3.0);
    float curv = 0.5 * (swAxis(uv, vec2(uSwTexel.x * rPx, 0.0), worldPos, N, maxJump) +
                        swAxis(uv, vec2(0.0, uSwTexel.y * rPx), worldPos, N, maxJump));
    float noise = wetNoise(worldPos.xz * 9.0 + worldPos.y * 6.3) * 0.6 + wetNoise(worldPos.zy * 23.0) * 0.4;
    vec4 m = swMasks(curv, ao, N.y, noise);
    // worn edges: paint/dirt rubbed off -> lighter, slightly desaturated, rougher
    float lum = dot(albedo, vec3(0.2126, 0.7152, 0.0722));
    vec3 worn = mix(albedo, vec3(lum), 0.4) * 1.7 + 0.05;
    albedo = mix(albedo, worn, m.x);
    roughness = mix(roughness, max(roughness, 0.75), m.x);
    albedo = mix(albedo, uSwGrimeColor * (0.7 + 0.6 * noise), m.y * 0.85);
    roughness = mix(roughness, 0.9, m.y * 0.6);
    albedo = mix(albedo, uSwMossColor * (0.75 + 0.5 * noise), m.z * 0.9);
    roughness = mix(roughness, 0.95, m.z);
    albedo = mix(albedo, uSwDustColor, m.w * 0.6);
    roughness = mix(roughness, 0.92, m.w * 0.7);
}
