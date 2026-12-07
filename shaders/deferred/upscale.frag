#version 330 core
in vec2 vUV;
uniform sampler2D uSrc;     // unit 0: internal-resolution HDR
uniform vec2 uSrcSize;      // internal resolution in pixels
uniform float uSharpen;     // RCAS sharpening amount (0 = plain bilinear)
uniform int uMode;         // 0 = bilinear, 1 = EASU-style lanczos2 + RCAS
out vec4 FragColor;
void main() {
    if (uMode == 0) {
        FragColor = vec4(texture(uSrc, vUV).rgb, 1.0);
        return;
    }
    vec2 srcPos = vUV * uSrcSize - 0.5;
    vec2 base = floor(srcPos);
    vec2 f = srcPos - base;
    vec3 acc = vec3(0.0);
    float wsum = 0.0;
    vec3 tap[9];
    int k = 0;
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) {
            float wx = (i == 1) ? 1.0 : sin(3.14159265 * (float(i - 1) - f.x)) / (3.14159265 * (float(i - 1) - f.x)) *
                                     sin(3.14159265 * (float(i - 1) - f.x) * 0.5) / (3.14159265 * (float(i - 1) - f.x) * 0.5);
            float wy = (j == 1) ? 1.0 : sin(3.14159265 * (float(j - 1) - f.y)) / (3.14159265 * (float(j - 1) - f.y)) *
                                     sin(3.14159265 * (float(j - 1) - f.y) * 0.5) / (3.14159265 * (float(j - 1) - f.y) * 0.5);
            float w = wx * wy;
            vec2 tuv = (base + vec2(float(i), float(j)) + 0.5) / uSrcSize;
            tap[k] = texture(uSrc, clamp(tuv, vec2(0.001), vec2(0.999))).rgb;
            acc += tap[k] * w;
            wsum += w;
            ++k;
        }
    vec3 c = acc / max(wsum, 1e-6);
    // RCAS-style cross sharpening from the 3x3 taps, clamped to the local min/max
    vec3 nb = tap[1] + tap[3] + tap[5] + tap[7];
    vec3 mn = min(c, min(min(tap[1], tap[3]), min(tap[5], tap[7])));
    vec3 mx = max(c, max(max(tap[1], tap[3]), max(tap[5], tap[7])));
    vec3 sharp = clamp(c + (c * 4.0 - nb) * (uSharpen * 0.25), mn, mx);
    FragColor = vec4(sharp, 1.0);
}
