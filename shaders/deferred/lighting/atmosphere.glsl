// P3 physically based atmosphere (Effect::Atmosphere) + cloud shadows (Effect::CloudShadows).
// CPU twins + constants: render/atmosphere.hpp (units: km, coefficients per km).
uniform int uAtmEnabled;
uniform vec4 uAtmParams;      // rayleigh, haze, ozone, mieG
uniform float uAtmMs;         // isotropic multiple-scattering share
uniform float uAtmSunScale;   // sunIntensity * skyExposure
uniform float uAtmCamH;       // camera altitude in km
uniform float uAtmGroundAlt;  // metres above sea level of world y = 0
uniform float uAtmAerialScale;
uniform float uAtmAerialStrength;
uniform int uAtmSkySteps;
uniform int uAtmAerialSteps;
uniform vec3 uAtmCloudLit;    // sunlit cloud colour (transmittance to the cloud layer * sun)
uniform vec3 uAtmCloudShade;  // shaded cloud colour (sky ambient)
const float kAtmR = 6360.0, kAtmTop = 6460.0, kAtmHR = 8.0, kAtmHM = 1.2;
const vec3 kAtmRay = vec3(5.802e-3, 13.558e-3, 33.1e-3);
const vec3 kAtmOzo = vec3(0.650e-3, 1.881e-3, 0.085e-3);
const float kAtmMieS = 3.996e-3, kAtmMieE = 4.44e-3, kAtmPi = 3.14159265;
// CPU twin: atmChapman()
float atmChapman(float X, float h, float cosZ) {
    float c = sqrt(X + h);
    if (cosZ >= 0.0) return c / (c * cosZ + 1.0) * exp(-h);
    float x0 = sqrt(max(0.0, 1.0 - cosZ * cosZ)) * (X + h);
    return 2.0 * sqrt(x0) * exp(X - x0) - c / (c * -cosZ + 1.0) * exp(-h);
}
// CPU twin: atmTransmittance()
vec3 atmTransmittance(float h, float cosZ) {
    h = max(h, 0.0);
    float chR = atmChapman(kAtmR / kAtmHR, h / kAtmHR, cosZ);
    float chM = atmChapman(kAtmR / kAtmHM, h / kAtmHM, cosZ);
    float vertR = atmChapman(kAtmR / kAtmHR, h / kAtmHR, 1.0);
    float airmass = min(chR / max(vertR, 1e-12), 60.0);
    vec3 tau = kAtmRay * kAtmHR * chR * uAtmParams.x + kAtmMieE * kAtmHM * chM * uAtmParams.y
             + kAtmOzo * 15.0 * airmass * (h < 40.0 ? 1.0 : 0.0) * uAtmParams.z;
    return exp(-tau);
}
float atmPhaseR(float c) { return 3.0 / (16.0 * kAtmPi) * (1.0 + c * c); }
float atmPhaseM(float c, float g) {
    float g2 = g * g;
    return 3.0 / (8.0 * kAtmPi) * (1.0 - g2) * (1.0 + c * c) / ((2.0 + g2) * pow(max(1.0 + g2 - 2.0 * g * c, 1e-6), 1.5));
}
float atmRaySphere(float r, float mu, float R) {
    float b = r * mu, c = r * r - R * R, disc = b * b - c;
    if (disc < 0.0) return -1.0;
    float sq = sqrt(disc), t0 = -b - sq, t1 = -b + sq;
    return t0 > 0.0 ? t0 : (t1 > 0.0 ? t1 : -1.0);
}
// CPU twin: atmIntegrate(); returns in-scatter (per unit sun) and transmittance
void atmIntegrate(float hKm, vec3 dir, float maxKm, vec3 sunDir, int steps, out vec3 L, out vec3 T) {
    L = vec3(0.0);
    T = vec3(1.0);
    float r0 = kAtmR + max(hKm, 0.001);
    float tTop = atmRaySphere(r0, dir.y, kAtmTop);
    float tGround = atmRaySphere(r0, dir.y, kAtmR);
    if (tGround > 0.0) tTop = tGround;
    if (tTop <= 0.0) return;
    float tMax = min(maxKm, tTop);
    int n = max(steps, 1);
    float dt = tMax / float(n);
    float cosT = dot(dir, sunDir);
    float iso = uAtmMs / (4.0 * kAtmPi);
    float phR = atmPhaseR(cosT) + iso, phM = atmPhaseM(cosT, uAtmParams.w) + iso;
    for (int i = 0; i < 48; ++i) {
        if (i >= n) break;
        float t = (float(i) + 0.5) * dt;
        vec3 p = vec3(0.0, r0, 0.0) + dir * t;
        float r = length(p);
        float h = r - kAtmR;
        float cosS = dot(p, sunDir) / r;
        float dR = exp(-h / kAtmHR) * uAtmParams.x;
        float dM = exp(-h / kAtmHM) * uAtmParams.y;
        float dO = max(0.0, 1.0 - abs(h - 25.0) / 15.0) * uAtmParams.z;
        vec3 sigT = kAtmRay * dR + kAtmMieE * dM + kAtmOzo * dO;
        vec3 sc = kAtmRay * dR * phR + kAtmMieS * dM * phM;
        vec3 e = exp(-sigT * dt);
        vec3 seg = (vec3(1.0) - e) / max(sigT, vec3(1e-9));
        L += T * sc * atmTransmittance(h, cosS) * seg;
        T *= e;
    }
}
vec3 atmSky(vec3 ray) {
    // the background below the horizon shows the sky at the horizon (no planet-ground band)
    vec3 r = ray;
    if (r.y < 0.0) {
        float lxz = length(r.xz);
        r = lxz > 1e-5 ? vec3(r.x / lxz, 0.0, r.z / lxz) : vec3(1.0, 0.0, 0.0);
    }
    vec3 L, T;
    atmIntegrate(uAtmCamH, r, 1e9, uSunDir, clamp(uAtmSkySteps, 4, 48), L, T);
    return L * uAtmSunScale;
}
// aerial perspective of a lit surface at worldPos (world metres -> air km via uAtmAerialScale)
vec3 atmAerial(vec3 lit, vec3 worldPos) {
    vec3 d = worldPos - uCamPos;
    float dist = length(d);
    if (dist < 1e-3 || uAtmAerialStrength <= 0.0) return lit;
    vec3 L, T;
    atmIntegrate(uAtmCamH, d / dist, dist * uAtmAerialScale * 0.001, uSunDir, clamp(uAtmAerialSteps, 2, 16), L, T);
    vec3 outC = lit * T + L * uAtmSunScale;
    return mix(lit, outC, clamp(uAtmAerialStrength, 0.0, 1.0));
}
