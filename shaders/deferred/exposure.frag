#version 330 core
// P1 eye adaptation: meters the HDR frame (center-weighted average of log2 luminance on a
// 32x32 grid) and adapts the previous frame's value toward it. Renders into the 1x1
// "exposure" feedback target: .r = adapted log2 average luminance.
// CPU twins: meteringWeight() / adaptLogLuminance() in render/camera_exposure.hpp.
in vec2 vUV;
uniform sampler2D uHdr;   // unit 0: HDR frame (after TAA, internal resolution)
uniform sampler2D uPrev;  // unit 1: previous frame's "exposure" (feedback copy)
uniform float uDt;        // seconds since the last frame
uniform float uSpeedUp;   // 1/s toward a brighter scene
uniform float uSpeedDown; // 1/s toward a darker scene
uniform int uReset;       // 1 = no valid history: take the metered value directly
uniform float uMinLog;
uniform float uMaxLog;
out vec4 FragColor;
void main() {
    const int N = 32;
    float sumW = 0.0, sumL = 0.0;
    for (int y = 0; y < N; ++y) {
        for (int x = 0; x < N; ++x) {
            vec2 uv = (vec2(float(x), float(y)) + 0.5) / float(N);
            vec3 c = textureLod(uHdr, uv, 0.0).rgb;
            float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
            float lg = clamp(log2(max(l, 1e-5)), uMinLog, uMaxLog);
            vec2 d = (uv - 0.5) * 2.0;
            float w = 1.0 - 0.75 * dot(d, d) * 0.5;
            sumL += lg * w;
            sumW += w;
        }
    }
    float target = sumL / max(sumW, 1e-6);
    float prev = texelFetch(uPrev, ivec2(0, 0), 0).r;
    float outLog = target;
    if (uReset == 0 && !(isnan(prev) || isinf(prev))) {
        float rate = target > prev ? uSpeedUp : uSpeedDown;
        float k = 1.0 - exp(-max(uDt, 0.0) * max(rate, 0.0));
        outLog = prev + (target - prev) * k;
    }
    FragColor = vec4(outLog, target, 0.0, 1.0);
}
