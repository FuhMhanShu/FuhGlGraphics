#version 330 core
in vec2 vUV;
uniform sampler2D uSrc;     // unit 0: LDR chain input (output resolution)
uniform sampler2D uGNormal; // unit 1: G-buffer normal, n*0.5+0.5 (internal resolution)
uniform sampler2D uGDepth;  // unit 2: G-buffer depth (internal resolution)
uniform sampler2D uGPbr;    // unit 3: G-buffer pbr, a = subsurface factor (leaves, grass)
uniform int uComicEnabled;
uniform float uLevels;        // posterize color levels (clamped >= 2)
uniform float uEdgeStrength;  // Sobel response scale
uniform float uEdgeThreshold; // response above this starts an ink edge
uniform float uSaturation;    // cel saturation boost (1 = unchanged)
uniform float uPlantInk;      // ink left on thin materials (subsurface > 0), 1 = all
uniform float uInkFade;       // distance where inner lines start to fade, 0 = off
uniform int uKeepHue;         // 1: steps on the brightest channel, the hue stays
uniform vec3 uRimColor;       // light along silhouettes facing the sun, (0,0,0) = off
uniform vec2 uRimStep;        // uv step on screen towards the light
uniform vec3 uInkColor;       // ink/outline color
uniform sampler2D uGMatId;    // unit 4: material ID / 255
uniform vec2 uFigureIds;      // first and last material ID of figures, first 0 = none
uniform vec2 uFigureLook;     // ink left on figures, brightening
uniform vec3 uFigureRim;      // light along the whole silhouette of a figure
uniform vec2 uTexelG;         // 1 / internal G-buffer size
uniform float uZNear, uZFar;
out vec4 FragColor;
float linearize(float d) { return 2.0 * uZNear * uZFar / max(uZFar + uZNear - d * (uZFar - uZNear), 1e-6); }
// edge response in ~[0,1]: relative linear-depth difference + normal difference over 8 taps
float edgeResponse(vec2 uv) {
    float d0 = linearize(texture(uGDepth, uv).r);
    vec3 n0 = texture(uGNormal, uv).rgb * 2.0 - 1.0;
    float depthEdge = 0.0;
    float normalEdge = 0.0;
    for (int i = 0; i < 8; ++i) {
        vec2 o = vec2(cos(float(i) * 0.7854), sin(float(i) * 0.7854)) * uTexelG;
        float dn = linearize(texture(uGDepth, uv + o).r);
        depthEdge = max(depthEdge, abs(dn - d0) / max(d0, 1.0));
        vec3 nn = texture(uGNormal, uv + o).rgb * 2.0 - 1.0;
        normalEdge = max(normalEdge, length(nn - n0));
    }
    if (uInkFade > 0.0) normalEdge *= mix(1.0, 0.2, smoothstep(uInkFade, uInkFade * 3.0, d0));
    return depthEdge * 0.6 + normalEdge * 0.5;
}
bool isFigure(vec2 uv) {
    float id = floor(texture(uGMatId, uv).r * 255.0 + 0.5);
    return uFigureIds.x > 0.5 && id >= uFigureIds.x && id <= uFigureIds.y;
}
void main() {
    vec3 c = texture(uSrc, vUV).rgb;
    if (uComicEnabled != 1) { FragColor = vec4(c, 1.0); return; }
    bool figure = isFigure(vUV);
    if (figure) c = pow(c, vec3(1.0 / (1.0 + uFigureLook.y))); // lifts the dark parts most
    float levels = max(uLevels, 2.0);
    vec3 cel = floor(c * levels + 0.5) / levels; // posterize
    if (uKeepHue == 1) {
        float top = max(c.r, max(c.g, c.b));
        // never down to black: the darkest step keeps half a level
        cel = c * (max(floor(top * levels + 0.5), 0.5) / levels / max(top, 1e-4));
        cel = mix(c, cel, smoothstep(0.0, 0.5 / levels, top));
    }
    float lum = dot(cel, vec3(0.299, 0.587, 0.114));
    cel = clamp(mix(vec3(lum), cel, uSaturation), 0.0, 1.0); // cel saturation
    float edge = smoothstep(uEdgeThreshold, uEdgeThreshold * 2.5, edgeResponse(vUV) * uEdgeStrength);
    if (uPlantInk < 1.0) {
        // Leaves and blades are smaller than a few pixels: outlines would turn them black. The
        // neighbours count too, or the ground next to a blade still gets its outline.
        float thin = texture(uGPbr, vUV).a;
        for (int i = 0; i < 8; ++i) {
            vec2 o = vec2(cos(float(i) * 0.7854), sin(float(i) * 0.7854)) * uTexelG;
            thin = max(thin, texture(uGPbr, vUV + o).a);
        }
        edge *= mix(1.0, uPlantInk, step(0.02, thin));
    }
    if (figure) {
        edge *= uFigureLook.x;
        float near = linearize(texture(uGDepth, vUV).r), away = 0.0;
        for (int i = 0; i < 8; ++i) {
            vec2 o = vec2(cos(float(i) * 0.7854), sin(float(i) * 0.7854)) * uTexelG * 1.3;
            if (!isFigure(vUV + o)) away = max(away, linearize(texture(uGDepth, vUV + o).r) - near);
        }
        float rim = smoothstep(0.1, 0.5, away);
        cel = min(cel + uFigureRim * rim, vec3(1.0));
        edge *= 1.0 - 0.8 * rim * step(0.001, dot(uFigureRim, uFigureRim));
    }
    if (dot(uRimColor, uRimColor) > 0.0) {
        // Screen-space rim light: towards the light the scene falls away behind this surface.
        float near = linearize(texture(uGDepth, vUV).r);
        float behind = linearize(texture(uGDepth, vUV + uRimStep).r);
        float rim = smoothstep(0.015, 0.05, (behind - near) / max(near, 1.0));
        rim *= step(near, uZFar * 0.9) * (1.0 - step(0.02, texture(uGPbr, vUV).a) * 0.6);
        cel = min(cel + uRimColor * rim * (0.35 + 0.65 * lum), vec3(1.0));
        edge *= 1.0 - 0.7 * rim;
    }
    FragColor = vec4(mix(cel, uInkColor, edge), 1.0);
}
