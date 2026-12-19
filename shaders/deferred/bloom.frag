#version 330 core
in vec2 vUV;
uniform sampler2D uSrc; // unit 0: hdrV (lighting + water + particles + G21 fog)
uniform int uBloomEnabled;
uniform float uThreshold;
uniform float uStrength;
uniform float uRadius;
uniform vec2 uTexel;
uniform float uGlare;       // lightning flash 0..1: wide glare around very hot pixels (the bolt)
uniform float uGlareRadius; // glare reach in pixels
out vec4 FragColor;
void main() {
    vec3 c = texture(uSrc, vUV).rgb;
    if (uBloomEnabled != 1) { FragColor = vec4(c, 1.0); return; }
    const float golden = 2.39996323;
    vec3 acc = vec3(0.0);
    for (int i = 0; i < 9; ++i) {
        float a = float(i) * golden;
        float r = (0.35 + 0.65 * float(i) / 9.0) * uRadius;
        vec2 off = vec2(cos(a), sin(a)) * r * uTexel;
        vec3 s = texture(uSrc, vUV + off).rgb;
        acc += max(s - vec3(uThreshold), vec3(0.0)); // per-channel bright-pass
    }
    vec3 glare = vec3(0.0);
    if (uGlare > 0.001) {
        // lightning glare: a wide, soft halo (dense near the bolt, reaching uGlareRadius px)
        // that only picks up very hot pixels; the spiral is rotated per pixel (TAA averages it)
        float rot = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
        for (int i = 0; i < 28; ++i) {
            float t = (float(i) + 0.5) / 28.0;
            float a = float(i) * golden + rot;
            float r = 2.0 + t * t * uGlareRadius;
            vec3 s = texture(uSrc, vUV + vec2(cos(a), sin(a)) * r * uTexel).rgb;
            glare += max(s - vec3(3.0), vec3(0.0)) / (1.0 + r * 0.12);
        }
        glare = glare / 28.0 * uGlare * vec3(1.0, 1.08, 1.35); // cold blue-white
    }
    FragColor = vec4(c + (acc / 9.0) * uStrength + glare * 3.2, 1.0);
}
