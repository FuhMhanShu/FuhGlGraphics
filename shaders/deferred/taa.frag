#version 330 core
in vec2 vUV;
uniform sampler2D uCur;    // unit 0: current HDR frame
uniform sampler2D uMotion; // unit 1: G-buffer motion vectors (prevUV - curUV)
uniform sampler2D uHist;   // unit 2: previous accumulated frame (feedback)
uniform float uAlpha;      // 1 on the first frame / when TAA is off (pure copy)
uniform vec2 uTexel;       // 1 / internal resolution
out vec4 FragColor;
void main() {
    vec3 c = texture(uCur, vUV).rgb;
    vec2 m = texture(uMotion, vUV).rg;
    vec3 h = texture(uHist, clamp(vUV + m, vec2(0.001), vec2(0.999))).rgb;
    vec3 mn = c, mx = c;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y) {
            vec3 s = texture(uCur, vUV + vec2(float(x), float(y)) * uTexel).rgb;
            mn = min(mn, s);
            mx = max(mx, s);
        }
    h = clamp(h, mn, mx);
    FragColor = vec4(mix(h, c, uAlpha), 1.0);
}
