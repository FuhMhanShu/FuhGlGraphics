
uniform float uWaterLevelWorld;  // world y of the water plane (<= 0 disables the effect)
uniform float uBridgeWaterline;  // strength 0..1
void applyBridgeWaterline(inout vec3 albedo, inout float roughness, vec3 worldPos, float matId) {
    if (uBridgeWaterline <= 0.0 || uWaterLevelWorld <= 0.0) return;
    float bridge = (matId > 9.5 && matId < 10.5) ? 1.0 : 0.0; // material ID 10 = bridge meshes
    if (bridge < 0.5) return;
    float h = worldPos.y - uWaterLevelWorld;        // Differenz WorldPos.y - WaterLevel
    float band = 1.0 - smoothstep(0.05, 1.1, h);    // Band knapp ueber dem Wasserspiegel
    if (band <= 0.0) return;
    float algae = wetNoise(worldPos.xz * 1.7 + worldPos.y * 2.3);
    float w = band * clamp(uBridgeWaterline, 0.0, 1.0);
    albedo *= 1.0 - 0.45 * w;                       // dunkel + nass
    albedo = mix(albedo, uWeatherMoss * (0.75 + 0.45 * algae),
                 clamp(w * smoothstep(0.35, 0.75, algae), 0.0, 0.85)); // Algen-/Moosbelag
    roughness = mix(roughness, 0.08, w);           // feucht: niedrige Roughness
}
