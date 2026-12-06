
uniform int uWeatheringEnabled;
uniform float uWeatherStrength;
uniform float uWeatherHumidity;
uniform float uWeatherBaseY;
uniform float uWeatherRainStreaks;
uniform vec3 uWeatherSoil;
uniform vec3 uWeatherMoss;
uniform vec3 uWeatherBrick;   // exposed masonry under chipped plaster
uniform sampler2D uGMatId;   // unit 25: G-buffer material ID
void applyWeathering(inout vec3 albedo, inout float roughness, vec3 worldPos, vec3 N, float matId) {
    if (uWeatheringEnabled != 1 || uWeatherStrength <= 0.0) return;
    float building = (matId > 4.5 && matId < 8.5) ? 1.0 : 0.0;
    if (building < 0.5) return;
    float s = clamp(uWeatherStrength, 0.0, 1.0);
    float hum = clamp(uWeatherHumidity, 0.0, 1.0);
    // moss/lichen: upward faces (roofs, window sills) + north-facing walls (north = -z)
    float up = smoothstep(0.25, 0.65, N.y);
    float north = clamp(dot(N, vec3(0.0, 0.0, -1.0)), 0.0, 1.0) * (1.0 - up);
    float mossN = wetNoise(worldPos.xz * 0.9 + worldPos.y * 0.35);
    float moss = hum * s * (up * 0.75 + north * 0.55) * smoothstep(0.45, 0.75, mossN);
    albedo = mix(albedo, uWeatherMoss * (0.75 + 0.5 * mossN), clamp(moss, 0.0, 0.85));
    // splash stain / rising damp in the lowest ~2 m, tinted with the local soil color
    float h = worldPos.y - uWeatherBaseY;
    float splashN = wetNoise(worldPos.xz * 2.2);
    float splash = smoothstep(1.9, 0.15, h) * (0.45 + 0.55 * splashN) * s;
    albedo = mix(albedo, uWeatherSoil * 0.55, clamp(splash * 0.85, 0.0, 0.9));
    // rain streaks: vertically stretched noise on wall faces (run downward from sills/eaves)
    float streakN = wetNoise(vec2(dot(worldPos.xz, vec2(1.0, 0.37)) * 5.0, worldPos.y * 0.28));
    float wall = 1.0 - clamp(N.y, 0.0, 1.0);
    float streak = smoothstep(0.62, 0.95, streakN) * wall * hum * clamp(uWeatherRainStreaks, 0.0, 1.0) * s;
    albedo *= 1.0 - 0.38 * clamp(streak, 0.0, 1.0);
    // plaster chipping on walls (matId 5): noise-masked patches near the ground flake off and
    // expose the masonry underneath (brick color + rough, matte surface)
    if (matId > 4.5 && matId < 5.5) {
        float chipN = wetNoise(worldPos.xz * 6.0 + vec2(0.0, worldPos.y * 3.0));
        float chip = smoothstep(0.55, 0.85, chipN) * (0.35 + 0.65 * smoothstep(1.2, 0.1, h)) * s;
        albedo = mix(albedo, uWeatherBrick * (0.8 + 0.4 * chipN), clamp(chip * 0.9, 0.0, 0.9));
        roughness = mix(roughness, 0.95, clamp(chip, 0.0, 1.0));
    }
}
