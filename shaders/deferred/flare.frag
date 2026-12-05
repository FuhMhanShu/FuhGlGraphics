#version 330 core
in vec2 vUV;
uniform sampler2D uSrc; // unit 0: hdrB
uniform vec2 uTexel;
uniform vec2 uSunUV;      // sun screen position (valid when uSunValid == 1)
uniform int uSunValid;
uniform int uAnamorphicEnabled;
uniform int uFlareEnabled;
uniform float uAnamorphicStrength;
uniform float uAnamorphicStretch;   // texels per tap
uniform float uAnamorphicThreshold; // HDR luminance threshold of the streak source
uniform vec3 uAnamorphicTint;
uniform float uFlareStrength;
uniform vec3 uFlareTint;
out vec4 FragColor;
float lum3(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
void main() {
    vec3 col = texture(uSrc, vUV).rgb;
    if (uAnamorphicEnabled == 1) {
        const int N = 16;
        vec3 streak = vec3(0.0);
        float wsum = 0.0;
        for (int i = -N; i <= N; ++i) {
            vec2 uv = vec2(clamp(vUV.x + float(i) * uTexel.x * uAnamorphicStretch, 0.0, 1.0), vUV.y);
            vec3 s = texture(uSrc, uv).rgb;
            float w = exp(-abs(float(i)) / 6.0);
            streak += max(s - vec3(uAnamorphicThreshold), vec3(0.0)) * w;
            wsum += w;
        }
        col += uAnamorphicTint * uAnamorphicStrength * (streak / max(wsum, 1e-5));
    }
    if (uFlareEnabled == 1 && uSunValid == 1) {
        vec2 d = vUV - uSunUV;
        col += uFlareTint * uFlareStrength * 0.6 * exp(-dot(d, d) * 220.0); // central glow
        vec2 center = vec2(0.5, 0.5);
        for (int k = 0; k < 6; ++k) { // inverted ghosts through the screen center
            float g = 0.35 + 0.22 * float(k);
            vec2 guv = clamp(center + (uSunUV - center) * (-g), vec2(0.0), vec2(1.0));
            float r = length(vUV - guv);
            float rad = 0.05 + 0.035 * float(k % 3);
            float sprite = smoothstep(rad, rad * 0.25, r);
            vec3 tint = uFlareTint * (0.6 + 0.4 * sin(float(k) * 1.7 + 1.3));
            float srcLum = lum3(texture(uSrc, guv).rgb);
            col += tint * sprite * uFlareStrength * (0.12 + 0.25 * srcLum);
        }
        float streakV = exp(-abs(d.x) * 900.0) * exp(-abs(d.y) * 18.0); // vertical diffraction streak
        col += uFlareTint * uFlareStrength * 0.35 * streakV;
    }
    FragColor = vec4(col, 1.0);
}
