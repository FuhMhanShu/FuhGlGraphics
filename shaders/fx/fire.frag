#version 330 core
in vec2 vUV;
uniform sampler2D uHdr;   // unit 0
uniform sampler2D uGDepth; // unit 1
uniform mat4 uInvViewProj;
uniform vec3 uCamPos;
uniform int uFireCount;
uniform vec4 uFirePos[4]; // xyz = base, w = radius
uniform vec4 uFireA[4];   // height, temperature, ambient, intensity
uniform vec4 uFireB[4];   // turbulence, soot, time, seed
uniform vec3 uBBColor[32]; // blackbody rgb (luminance 1), 500 K .. 2600 K
uniform float uBBLum[32];  // relative luminance (1 at 1500 K)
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
vec3 blackbody(float T) {
    float x = clamp((T - 500.0) / 2100.0, 0.0, 1.0) * 31.0;
    int i = int(floor(x)); int j = min(i + 1, 31); float f = x - float(i);
    return mix(uBBColor[i] * uBBLum[i], uBBColor[j] * uBBLum[j], f);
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
    vec3 base = texture(uHdr, vUV).rgb;
    float d = texture(uGDepth, vUV).r;
    vec4 wp = uInvViewProj * vec4(vUV * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    vec3 scenePos = wp.xyz / wp.w;
    vec4 fp = uInvViewProj * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
    vec3 rd = normalize(fp.xyz / fp.w - uCamPos);
    float tScene = d < 0.99999 ? length(scenePos - uCamPos) : 1e6;
    vec3 L = vec3(0.0); float trans = 1.0;
    float jitter = fxHash(vec3(gl_FragCoord.xy, uFrame));
    for (int k = 0; k < 4; ++k) {
        if (k >= uFireCount) break;
        vec3 P = uFirePos[k].xyz; float R = uFirePos[k].w;
        float H = uFireA[k].x, Tmax = uFireA[k].y, Tamb = uFireA[k].z, I = uFireA[k].w;
        float turb = uFireB[k].x, soot = uFireB[k].y, t = uFireB[k].z, seed = uFireB[k].w;
        vec3 ext = vec3(R * 1.6, H * 1.45, R * 1.6);
        float t0, t1;
        if (!boxHit(uCamPos, rd, P - vec3(ext.x, 0.02 * H, ext.z), P + ext, t0, t1)) continue;
        t1 = min(t1, tScene);
        if (t1 <= t0) continue;
        const int STEPS = 48;
        float ds = (t1 - t0) / float(STEPS);
        float tt = t0 + ds * jitter;
        for (int s = 0; s < STEPS; ++s, tt += ds) {
            vec3 q = uCamPos + rd * tt - P;
            float y = q.y / H;
            if (y < 0.0 || y > 1.45) continue;
            // campfire = several flame tongues rising from the fuel bed (each a swaying
            // teardrop with its own height/phase) eroded by upward-advected turbulence
            float rise = t * (2.0 + 2.0 * y);
            vec3 nq = q / max(R, 1e-3) * vec3(2.6, 1.1, 2.6) + vec3(seed * 3.1, -rise, seed * 1.7);
            vec3 warp = vec3(fxNoise(nq * 0.7), 0.0, fxNoise(nq * 0.7 + 13.0)) - vec3(0.5, 0.0, 0.5);
            float n = fxFbm(nq + warp * 1.5);
            float field = -4.0;
            for (int j = 0; j < 6; ++j) {
                float fj = float(j) + seed * 7.0;
                float ang = fj * 2.399;
                float rad = (j == 0) ? 0.0 : R * (0.35 + 0.25 * fxHash(vec3(fj, 1.0, 2.0)));
                vec2 c = vec2(cos(ang), sin(ang)) * rad;
                float hj = H * ((j == 0) ? 1.0 : 0.5 + 0.35 * fxHash(vec3(fj, 5.0, 1.0)))
                         * (0.85 + 0.15 * sin(t * (5.0 + fj) + fj));
                float yj = q.y / hj;
                if (yj > 1.2) continue;
                vec2 sway = vec2(sin(t * 3.1 + fj * 1.7 + q.y * 4.0 / H), cos(t * 2.7 + fj + q.y * 3.0 / H))
                          * R * 0.22 * turb * yj * yj;
                float wj = R * ((j == 0) ? 0.75 : 0.45) * pow(max(1.0 - yj, 0.0), 0.7);
                vec2 d2 = q.xz - c - sway;
                float fl = 1.0 - dot(d2, d2) / max(wj * wj, 1e-6);
                field = max(field, fl);
            }
            float hraw = field * (1.0 - 0.35 * y) + (n - 0.55) * 0.9 * turb;
            float heat = clamp(hraw, 0.0, 1.0);
            float dens = smoothstep(0.04, 0.22, heat);
            // luminous soot glows from ~950 K (visible flame edge) up to the core temperature
            float T = mix(1000.0, Tmax, pow(heat, 0.6));
            // blue premixed zone at the very base (CH* emission), tiny
            float blue = smoothstep(0.1, 0.0, y) * smoothstep(0.3, 0.8, heat) * 0.2;
            vec3 em = blackbody(T) * dens + vec3(0.15, 0.3, 1.0) * blue;
            L += trans * em * (I * 3.2 * ds / max(R, 0.05));
            // cooled soot above the luminous tips absorbs (dark wisps, only inside the plume)
            float rr = length(q.xz) / R;
            float plume = exp(-rr * rr * 1.2) * smoothstep(1.55, 0.9, rr) * smoothstep(1.45, 1.05, y);
            float smoke = soot * smoothstep(0.6, 1.2, y) * plume * smoothstep(-0.6, -0.1, hraw) * (1.0 - dens) * (0.4 + n);
            trans *= exp(-smoke * 3.0 * ds / max(R, 0.05));
        }
    }
    FragColor = vec4(base * trans + L, 1.0);
}
