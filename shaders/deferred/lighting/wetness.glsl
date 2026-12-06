
uniform int uWetnessEnabled;
uniform float uWetness;        // global rain amount 0..1
uniform float uWetnessPuddle;  // puddle mask strength 0..1
uniform float uWetnessNoiseScale;
uniform int uWetSimOn;         // 1 = per-pixel wetness from the sim field atlas (unit 29)
uniform sampler2D uWetSim;     // RGBA16F: r moisture, g surface wetness, b vegetation, a char
uniform vec2 uWetSimGrid;      // cells (w, h)
uniform vec3 uWetSimOriginCell; // xz of the grid's left/top edge, cell size in z
float wetHash(vec2 p) {
    p = fract(p * vec2(0.1031, 0.1030));
    p += dot(p, p.yx + 33.33);
    return fract((p.x + p.y) * p.x);
}
float wetNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = wetHash(i);
    float b = wetHash(i + vec2(1.0, 0.0));
    float c = wetHash(i + vec2(0.0, 1.0));
    float d = wetHash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
uniform float uWetSurf[96];   // G38: per material ID (gloss, darken, puddle), 32 slots
uniform int uWetVegAuto;      // green-dominant albedo = vegetation: no film / puddles
float wetVegetation(vec3 a) { return smoothstep(0.015, 0.08, a.g - max(a.r, a.b)); }
// surface-dependent rain response (mirror of wetSurfaceResponse() in render/wetness.hpp):
// sealed ground gets a film + puddles (mirror), porous ground darkens, vegetation stays matte
void applyWetness(inout vec3 albedo, inout float roughness, vec3 worldPos, inout vec3 N, float matId) {
    if (uWetnessEnabled != 1) return;
    float amount = uWetness;
    if (uWetSimOn == 1) {
        vec2 suv = (worldPos.xz - uWetSimOriginCell.xy) / (uWetSimOriginCell.z * uWetSimGrid);
        if (suv.x >= 0.0 && suv.x <= 1.0 && suv.y >= 0.0 && suv.y <= 1.0)
            amount = texture(uWetSim, suv).g;
    }
    if (amount <= 0.0) return;
    int id = clamp(int(matId + 0.5), 0, 31);
    float gloss = uWetSurf[id * 3], darken = uWetSurf[id * 3 + 1], pudAmt = uWetSurf[id * 3 + 2];
    float veg = uWetVegAuto == 1 ? wetVegetation(albedo) : 0.0;
    gloss *= 1.0 - 0.85 * veg;
    pudAmt *= 1.0 - veg;
    float a = clamp(amount, 0.0, 1.0);
    float up = clamp(N.y, 0.0, 1.0);
    float film = a * up;
    float n = wetNoise(worldPos.xz / max(uWetnessNoiseScale, 1e-6));
    // puddles fill the gaps of a bumpy (normal / POM mapped) pavement too: tested against a
    // relaxed up-facing threshold, and the water surface itself is flat (N -> up)
    float puddle = pudAmt * clamp(uWetnessPuddle, 0.0, 1.0) * smoothstep(0.7, 0.88, up)
                 * smoothstep(0.55, 0.72, n) * smoothstep(0.3, 0.8, a);
    albedo *= 1.0 - darken * film;
    albedo = mix(albedo, albedo * 0.45, puddle);
    roughness = mix(roughness, mix(roughness, 0.08, gloss), film);
    roughness = mix(roughness, 0.02, puddle);
    N = normalize(mix(N, vec3(0.0, 1.0, 0.0), puddle));
}
