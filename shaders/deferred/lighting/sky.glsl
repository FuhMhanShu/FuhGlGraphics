
uniform int uSkyEnabled;         // Effect::Sky on
uniform float uCloudCoverage;    // weather block: fraction of the sky covered by clouds
uniform float uCloudDensity;     // cloud thickness/darkness
uniform float uStormIntensity;   // 0..1 lightning activity (darkens the sky)
uniform float uWindSpeed;        // cloud scroll speed (world units/s)
uniform float uWindDir;          // radians in the XZ plane
uniform float uSkyTime;          // cloud field drift (seconds)
uniform float uSunVisibility;    // attenuates the sun disc behind clouds
uniform int uLightningEnabled;   // Effect::Lightning on
uniform float uLightningFlash;   // 0..1 flash envelope of the current strike
uniform vec3 uFlashTint;         // sky-flash color
uniform vec3 uMoonDir;           // G38 night: direction TO the moon
uniform float uMoonIllum;        // illuminated fraction 0..1
uniform float uStarVis;          // star visibility 0..1 (night, clear sky)
uniform int uCloudVolumetric;    // 1 = raymarched volumetric cloud layer, 0 = flat 2D layer
uniform int uCloudSteps;         // primary raymarch steps through the cloud slab
float skyHash(vec2 p) {
    p = fract(p * vec2(0.1031, 0.1030));
    p += dot(p, p.yx + 33.33);
    return fract((p.x + p.y) * p.x);
}
float skyNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = skyHash(i);
    float b = skyHash(i + vec2(1.0, 0.0));
    float c = skyHash(i + vec2(0.0, 1.0));
    float d = skyHash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
float skyFbm(vec2 p) {
    float sum = 0.0, amp = 0.5, norm = 0.0;
    for (int i = 0; i < 4; ++i) {
        sum += amp * skyNoise(p);
        norm += amp;
        amp *= 0.5;
        p = p * 2.03 + vec2(13.7, 7.1);
    }
    return sum / max(norm, 1e-6);
}
// 2D fBm cloud field on the sky dome: the view ray projected onto the plane y = 60,
// scrolled by the wind and uSkyTime, domain-warped -> billowy clouds
float skyCloudField(vec3 dir) {
    float y = max(dir.y, 0.02);
    vec2 p = dir.xz / y * 60.0;
    vec2 w = vec2(sin(uWindDir), cos(uWindDir)) * uWindSpeed * uSkyTime * 0.35; // 0 = +Z
    float warp = skyFbm(p * 0.11 + vec2(5.2, 1.3));
    return skyFbm((p + w + vec2(warp * 1.6, -warp * 1.2)) / 16.0);
}
// cloud cover mask 0..1: coverage shifts the fBm threshold (0 = clear, 1 = overcast),
// density scales how opaque the covered part is
float skyCloudCover(vec3 dir) {
    if (uCloudCoverage <= 0.001) return 0.0;
    float f = skyCloudField(dir);
    float t = 1.0 - uCloudCoverage;
    float m = smoothstep(t - 0.12, t + 0.12, f);
    // fade the layer into the horizon haze: the planar projection streaks near y = 0
    return m * clamp(uCloudDensity, 0.0, 1.0) * smoothstep(0.0, 0.12, dir.y);
}
// star field (twin of render/sky.hpp skyStarField): hash per lat/lon cell, ~0.6 % stars
float skyStars(vec3 ray) {
    if (ray.y <= 0.0) return 0.0;
    float lon = atan(ray.z, ray.x), lat = asin(clamp(ray.y, -1.0, 1.0));
    vec2 g = vec2(lon, lat) * 320.0;
    vec2 c = floor(g);
    float hv = skyHash(c);
    if (hv < 0.9988) return 0.0;
    vec2 sp = c + vec2(skyHash(c + vec2(7.0, 0.0)), skyHash(c + vec2(0.0, 3.0)));
    float d = length(g - sp);
    float mag = (hv - 0.9988) / 0.0012;
    float twinkle = 0.85 + 0.15 * sin(uSkyTime * 3.0 + hv * 400.0);
    return max(0.0, 1.0 - d / 0.4) * (0.6 + 3.0 * mag * mag) * smoothstep(0.0, 0.25, ray.y) * twinkle;
}
// moon disc with the phase terminator (lit side towards the sun) + soft halo
vec3 skyMoon(vec3 ray) {
    if (uMoonIllum <= 0.001 || uMoonDir.y < -0.05) return vec3(0.0);
    float c = dot(ray, uMoonDir);
    const float r = 0.0115;
    vec3 moonCol = vec3(0.85, 0.88, 0.95);
    float halo = pow(max(c, 0.0), 900.0) * 0.18 * uMoonIllum;
    if (c < cos(r)) return moonCol * halo;
    vec3 off = ray - uMoonDir * c;
    vec3 sunSide = uSunDir - uMoonDir * dot(uSunDir, uMoonDir);
    sunSide = length(sunSide) > 1e-5 ? normalize(sunSide) : vec3(1.0, 0.0, 0.0);
    float x = dot(off, sunSide) / r;
    float lit = smoothstep(1.0 - 2.0 * uMoonIllum - 0.08, 1.0 - 2.0 * uMoonIllum + 0.08, x);
    // a little surface mottling (maria)
    float maria = 0.8 + 0.2 * skyNoise((off.xz + off.yx) / r * 2.5 + 3.0);
    return moonCol * (2.2 * (0.06 + 0.94 * lit) * maria * uMoonIllum + halo);
}
// --- volumetric cloud layer (G38): a slab 1.2 km .. 2.6 km (thunderstorms tower up to ~6 km)
// above the camera, density = 3D fBm thresholded by the coverage, shaped by a height profile
// (flat bases, rounded tops), self-shadowed by a short light march toward the sun (Beer +
// powder term), lit with the same palette as the flat layer (warm at a low sun, dark at night).
float vHash(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}
float vNoise(vec3 p) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(vHash(i), vHash(i + vec3(1, 0, 0)), f.x), mix(vHash(i + vec3(0, 1, 0)), vHash(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(vHash(i + vec3(0, 0, 1)), vHash(i + vec3(1, 0, 1)), f.x), mix(vHash(i + vec3(0, 1, 1)), vHash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}
float vCloudBase() { return 1200.0; }
float vCloudTop() { return 2600.0 + 3400.0 * uStormIntensity; }
float vCloudDensity(vec3 p, int octaves) {
    float h = clamp((p.y - vCloudBase()) / (vCloudTop() - vCloudBase()), 0.0, 1.0);
    // flat base, rounded / anvil top; storms keep the column dense higher up
    float profile = smoothstep(0.0, 0.08, h) * (1.0 - smoothstep(0.35 + 0.45 * uStormIntensity, 1.0, h));
    vec2 wind = vec2(sin(uWindDir), cos(uWindDir)) * uWindSpeed * uSkyTime * 6.0;
    vec3 q = (p + vec3(wind.x, 0.0, wind.y)) / 1300.0 + vec3(0.0, 0.0, uSkyTime * 0.004);
    float n = 0.0, amp = 0.55, norm = 0.0;
    for (int i = 0; i < 4; ++i) {
        if (i >= octaves) break;
        n += amp * vNoise(q);
        norm += amp;
        amp *= 0.48;
        q = q * 2.07 + vec3(4.1, 1.7, 9.3);
    }
    n /= max(norm, 1e-4);
    // coverage threshold: 0 = no clouds, 1 = closed deck; denser toward the base
    float c = clamp(uCloudCoverage, 0.0, 1.0);
    // billowy cumulus: the profile erodes the noise toward base/top (rounded heads), steep remap
    float d = clamp((n * profile - (1.0 - c) * 0.55 - 0.18) * 5.5, 0.0, 1.0);
    return d * (0.6 + 0.8 * clamp(uCloudDensity, 0.0, 1.0));
}
// returns rgb = in-scattered cloud radiance, a = transmittance of the sky behind
vec4 volumetricClouds(vec3 ray, vec3 litCol, vec3 shadeCol) {
    if (ray.y <= 0.015 || uCloudCoverage <= 0.001) return vec4(0.0, 0.0, 0.0, 1.0);
    // P3: world-anchored (the layer no longer travels with the camera; cloud shadows match it)
    float t0 = (vCloudBase() - uCamPos.y) / ray.y, t1 = (vCloudTop() - uCamPos.y) / ray.y;
    if (t1 <= 0.0) return vec4(0.0, 0.0, 0.0, 1.0);
    t0 = max(t0, 0.0);
    t1 = min(t1, t0 + 9000.0);
    if (t0 > 60000.0) return vec4(0.0, 0.0, 0.0, 1.0);
    int steps = clamp(uCloudSteps, 8, 64);
    float ds = (t1 - t0) / float(steps);
    float t = t0 + ds * vHash(ray * 917.0 + vec3(uSkyTime)); // jitter: TAA resolves the banding
    float T = 1.0;
    vec3 col = vec3(0.0);
    const float sigma = 0.0042; // extinction per metre at density 1
    vec3 L = normalize(uSunDir.y > -0.05 ? uSunDir : vec3(uSunDir.x, 0.05, uSunDir.z));
    for (int i = 0; i < 64; ++i) {
        if (i >= steps || T < 0.03) break;
        vec3 p = uCamPos + ray * t;
        float d = vCloudDensity(p, 4);
        if (d > 0.002) {
            // light march toward the sun: optical depth of the cloud above this sample
            float od = 0.0;
            for (int k = 1; k <= 3; ++k) od += vCloudDensity(p + L * (float(k) * 180.0), 2) * 180.0;
            float sunT = exp(-od * sigma * 0.9);
            float powder = 1.0 - exp(-d * ds * sigma * 2.0);
            float hFrac = clamp((p.y - vCloudBase()) / (vCloudTop() - vCloudBase()), 0.0, 1.0);
            vec3 radiance = mix(shadeCol * (0.55 + 0.45 * hFrac), litCol, sunT * (0.35 + 0.65 * powder));
            float a = 1.0 - exp(-d * ds * sigma);
            col += T * radiance * a;
            T *= 1.0 - a;
        }
        t += ds;
    }
    // aerial perspective: far clouds fade into the horizon haze
    float fade = exp(-t0 / 38000.0);
    return vec4(col * fade, mix(1.0, T, fade));
}
vec3 proceduralSky(vec3 ray) {
    float sunEl = uSunDir.y;
    float day = smoothstep(-0.05, 0.15, sunEl);
    // warm horizon near sunrise/sunset: dusk peaks at sunEl ~ 0, vanishes at zenith/nadir
    float dusk = clamp(1.0 - abs(sunEl) / 0.22, 0.0, 1.0) * (1.0 - day)
               + clamp(sunEl / 0.18, 0.0, 1.0) * day * (1.0 - clamp(sunEl / 0.3, 0.0, 1.0));
    float skyShade = (1.0 - 0.75 * uCloudCoverage * uCloudDensity) * (1.0 - 0.4 * uStormIntensity);
    vec3 zen = mix(mix(vec3(0.008, 0.012, 0.030), vec3(0.10, 0.12, 0.30), dusk),
                   vec3(0.16, 0.34, 0.72), day) * skyShade;
    vec3 hor = mix(mix(vec3(0.020, 0.028, 0.060), vec3(0.95, 0.55, 0.28), dusk),
                   vec3(0.60, 0.72, 0.90), day) * skyShade;
    float h = clamp(ray.y, 0.0, 1.0);
    vec3 sky = mix(hor, zen, pow(h, 0.5));
    if (uAtmEnabled == 1) {
        // P3: physical sky; a faint night floor keeps the night readable, clouds dim it
        vec3 night = vec3(0.004, 0.006, 0.014) * (1.0 - day);
        sky = (atmSky(ray) + night) * mix(1.0, skyShade, 0.6);
    }
    // HDR sun disc + halo (bloom/god rays pick it up)
    float cosA = dot(ray, uSunDir);
    sky += uSunColor * (max(cosA, 0.0) > 0.99955 ? 1.0 : 0.0) * uSunVisibility;
    sky += uSunColor * pow(max(cosA, 0.0), 350.0) * 0.6 * uSunVisibility;
    // night: stars + moon (dimmed by the cloud deck)
    sky += vec3(0.9, 0.92, 1.0) * skyStars(ray) * uStarVis * 1.5;
    sky += skyMoon(ray) * (1.0 - 0.85 * uCloudCoverage * uCloudDensity);
    float cover = uCloudVolumetric == 1 ? 0.0 : skyCloudCover(ray);
    if (uCloudVolumetric == 1) {
        // same palette as the flat layer: sunlit tops, shaded bases, warm at a low sun, dark at night
        float sunUp = max(uSunDir.y, 0.0);
        float warmth = (1.0 - smoothstep(0.0, 0.3, sunEl)) * smoothstep(-0.1, 0.0, sunEl);
        vec3 litCol = mix(vec3(0.85, 0.86, 0.92), vec3(1.25, 1.2, 1.12), sunUp) * (0.45 + 0.55 * uSunVisibility);
        litCol = mix(litCol, litCol * vec3(1.35, 0.68, 0.42), warmth);
        vec3 shadeCol = mix(vec3(0.30, 0.33, 0.40), vec3(0.12, 0.13, 0.16), uStormIntensity) * (0.6 + 0.4 * day);
        float cloudDay = smoothstep(-0.12, 0.06, sunEl);
        vec3 nightCol = vec3(0.006, 0.008, 0.014) + vec3(0.016, 0.018, 0.026) * uMoonIllum;
        if (uAtmEnabled == 1) { // P3: clouds lit by the transmitted sun, shaded by the sky ambient
            litCol = uAtmCloudLit * (0.45 + 0.55 * uSunVisibility);
            shadeCol = mix(uAtmCloudShade, uAtmCloudShade * 0.45, uStormIntensity);
        }
        litCol = mix(nightCol * 1.4, litCol * skyShade, cloudDay);
        shadeCol = mix(nightCol, shadeCol * skyShade, cloudDay);
        vec4 vc = volumetricClouds(ray, litCol, shadeCol);
        sky = sky * vc.a + vc.rgb;
        // lightning inside the clouds
        if (uLightningEnabled == 1 && uLightningFlash > 0.0) sky += uFlashTint * uLightningFlash * (1.0 - vc.a) * 0.35;
    }
    if (cover > 0.0) {
        float sunUp = max(uSunDir.y, 0.0);
        vec3 cloudLit = mix(vec3(0.75, 0.78, 0.85), vec3(1.05, 1.0, 0.92), sunUp)
                        * (0.55 + 0.45 * uSunVisibility);
        vec3 cloudDark = vec3(0.16, 0.17, 0.20);
        // low sun: the cloud undersides glow orange-pink (sunrise / sunset)
        float warmth = (1.0 - smoothstep(0.0, 0.3, sunEl)) * smoothstep(-0.1, 0.0, sunEl);
        cloudLit = mix(cloudLit, cloudLit * vec3(1.25, 0.66, 0.42), warmth);
        vec3 cloud = mix(cloudLit, cloudDark, 1.0 - uCloudDensity * 0.5) * skyShade;
        // after dusk the clouds lose the sun: dark grey-blue, faintly moonlit
        float cloudDay = smoothstep(-0.12, 0.06, sunEl);
        vec3 cloudNight = vec3(0.006, 0.008, 0.014) + vec3(0.016, 0.018, 0.026) * uMoonIllum;
        cloud = mix(cloudNight, cloud, cloudDay);
        sky = mix(sky, cloud, clamp(cover, 0.0, 1.0));
    }
    if (uLightningEnabled == 1 && uLightningFlash > 0.0)
        sky += uFlashTint * uLightningFlash * (uCloudVolumetric == 1 ? 0.12 : 2.5); // volumetric: lit inside the clouds
    return sky;
}
// --- P3 cloud shadows (Effect::CloudShadows): optical depth of the volumetric cloud slab
// along the sun ray from a surface point (2-octave density, a few samples) ---
uniform int uCloudShadowsEnabled;
uniform float uCloudShadowStrength;
uniform int uCloudShadowSamples;
float cloudShadow(vec3 worldPos, vec3 L) {
    if (uCloudShadowsEnabled != 1 || uCloudCoverage <= 0.001 || L.y <= 0.02) return 1.0;
    float t0 = (vCloudBase() - worldPos.y) / L.y, t1 = (vCloudTop() - worldPos.y) / L.y;
    if (t1 <= 0.0) return 1.0;
    t0 = max(t0, 0.0);
    int n = clamp(uCloudShadowSamples, 2, 8);
    float ds = (t1 - t0) / float(n);
    float od = 0.0;
    for (int i = 0; i < 8; ++i) {
        if (i >= n) break;
        od += vCloudDensity(worldPos + L * (t0 + (float(i) + 0.5) * ds), 2) * ds;
    }
    float T = exp(-od * 0.0042 * 0.9); // same extinction as the cloud self-shadowing
    return mix(1.0, T, clamp(uCloudShadowStrength, 0.0, 1.0));
}
