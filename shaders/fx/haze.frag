#version 330 core
in vec2 vUV;
uniform sampler2D uHdr;   // unit 0
uniform sampler2D uGDepth; // unit 1
uniform mat4 uInvViewProj;
uniform vec3 uCamPos;
uniform vec3 uCamRight;
uniform vec3 uCamUp;
uniform float uTanHalfFov;
uniform float uAspect;
uniform int uFireCount;
uniform vec4 uFirePos[4]; // xyz = base, w = radius
uniform vec4 uFireA[4];   // height, temperature, ambient, plumeHeight
uniform vec4 uFireB[4];   // hazeStrength, eddyScale, time, seed
uniform float uFrame;
out vec4 FragColor;
float fxHash(vec3 p) {
    p = fract(p * vec3(443.897, 441.423, 437.195));
    p += dot(p, p.yzx + 19.19);
    return fract((p.x + p.y) * p.z);
}
float fxNoise(vec3 p) {
    vec3 i = floor(p); vec3 f = fract(p); vec3 u = f * f * (3.0 - 2.0 * f);
    float a = fxHash(i), b = fxHash(i + vec3(1,0,0)), c = fxHash(i + vec3(0,1,0));
    float d = fxHash(i + vec3(1,1,0)), e = fxHash(i + vec3(0,0,1));
    float f1 = fxHash(i + vec3(1,0,1)), g = fxHash(i + vec3(0,1,1));
    float h = fxHash(i + vec3(1,1,1));
    return mix(mix(mix(a, b, u.x), mix(c, d, u.x), u.y),
               mix(mix(e, f1, u.x), mix(g, h, u.x), u.y), u.z);
}
float fxFbm(vec3 p) {
    float v = 0.0, a = 0.5;
    for (int i = 0; i < 4; ++i) { v += a * fxNoise(p); p = p * 2.07 + vec3(5.1, 1.3, 7.7); a *= 0.5; }
    return v / 0.9375;
}
float plumeExcess(float dT, float H, float z) {
    if (z < 0.0) return 0.0;
    if (z <= H) return dT * (1.0 - 0.45 * z / H);
    float zv = 0.6 * H;
    return dT * 0.55 * pow(zv / (zv + (z - H)), 5.0 / 3.0);
}
float plumeRad(float R, float H, float z) {
    return z <= H ? R * (1.0 - 0.55 * clamp(z / H, 0.0, 1.0)) : R * 0.45 + 0.12 * (z - H);
}
float nAir(float T) { return 1.0 + 2.93e-4 * 288.15 / max(T, 1.0); }
float tempAt(vec3 q, int k) {
    float R = uFirePos[k].w, H = uFireA[k].x, Tmax = uFireA[k].y, Tamb = uFireA[k].z;
    float eddy = uFireB[k].y, t = uFireB[k].z, seed = uFireB[k].w;
    float b = plumeRad(R, H, q.y);
    float mean = plumeExcess(Tmax - Tamb, H, q.y) * exp(-dot(q.xz, q.xz) / (b * b));
    // intermittent turbulent mixing: hot gas pockets and entrained cold air are separated
    // by thin interfaces (ridged noise -> sharp temperature jumps, fluctuation ~ the mean
    // excess), eddies rise with the plume (~2 m/s) and grow with height
    float sc = eddy * (1.0 + 0.8 * max(q.y - H, 0.0));
    vec3 nq = q / sc + vec3(seed * 13.7, -t * 2.0 / sc, seed * 5.3);
    float n1 = 1.0 - abs(2.0 * fxNoise(nq) - 1.0);
    float n2 = 1.0 - abs(2.0 * fxNoise(nq * 2.3 + 7.0) - 1.0);
    float n = n1 * 0.65 + n2 * 0.35;
    return Tamb + mean * max(0.0, 1.0 + 1.6 * (n * n - 0.4));
}
bool boxHit(vec3 ro, vec3 rd, vec3 bmin, vec3 bmax, out float t0, out float t1) {
    vec3 inv = 1.0 / rd;
    vec3 ta = (bmin - ro) * inv, tb = (bmax - ro) * inv;
    vec3 lo = min(ta, tb), hi = max(ta, tb);
    t0 = max(max(lo.x, lo.y), max(lo.z, 0.0));
    t1 = min(min(hi.x, hi.y), hi.z);
    return t1 > t0;
}
void main() {
    float d = texture(uGDepth, vUV).r;
    vec4 wp = uInvViewProj * vec4(vUV * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    vec3 scenePos = wp.xyz / wp.w;
    vec4 fp = uInvViewProj * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
    vec3 rd = normalize(fp.xyz / fp.w - uCamPos);
    float tScene = d < 0.99999 ? length(scenePos - uCamPos) : 60.0;
    vec2 ang = vec2(0.0);
    for (int k = 0; k < 4; ++k) {
        if (k >= uFireCount) break;
        vec3 P = uFirePos[k].xyz; float R = uFirePos[k].w, H = uFireA[k].x, PH = uFireA[k].w;
        float bTop = plumeRad(R, H, H + PH) * 1.7;
        float t0, t1;
        if (!boxHit(uCamPos, rd, P - vec3(bTop, 0.0, bTop), P + vec3(bTop, H + PH, bTop), t0, t1)) continue;
        t1 = min(t1, tScene);
        if (t1 <= t0) continue;
        const int STEPS = 48;
        float ds = (t1 - t0) / float(STEPS);
        float tt = t0 + ds * 0.5; // no per-pixel jitter: neighbouring rays must see the same field
        float h = 0.2 * uFireB[k].y;
        vec2 a = vec2(0.0);
        for (int s = 0; s < STEPS; ++s, tt += ds) {
            vec3 q = uCamPos + rd * tt - P;
            float n0 = nAir(tempAt(q, k));
            float gr = (nAir(tempAt(q + uCamRight * h, k)) - n0) / h;
            float gu = (nAir(tempAt(q + uCamUp * h, k)) - n0) / h;
            // apparent shift of the background seen through this slab of air
            float lever = clamp((tScene - tt) / tScene, 0.0, 1.0);
            a += vec2(gr, gu) * (ds / n0) * lever;
        }
        ang += a * uFireB[k].x;
    }
    vec2 off = vec2(ang.x / (2.0 * uTanHalfFov * uAspect), ang.y / (2.0 * uTanHalfFov));
    vec2 uv2 = clamp(vUV + off, vec2(0.001), vec2(0.999));
    // keep foreground objects in front of the plume sharp: only displace into pixels
    // that are themselves behind the plume
    float d2 = texture(uGDepth, uv2).r;
    if (d2 < d - 0.002) uv2 = vUV;
    FragColor = vec4(texture(uHdr, uv2).rgb, 1.0);
}
