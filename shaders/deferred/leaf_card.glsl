// Leaf cards (procedural/foliage.hpp): a quad tagged by its u shows a sprig instead of its own shape.
// u in [-20, -19]: broad leaves, u in [-24, -23]: needles; v in [0, 1] from the twig to the tip.
// No texture: near by single leaves with a midrib, far away their closed outline, so nothing flickers.
// CPU twin: leafCardCovers() in src/procedural/foliage.cpp.
vec2 leafCardHash(vec2 p) {
    vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return fract((q.xx + q.yz) * q.zy);
}
bool isLeafCard(vec2 uv) { return uv.x >= -24.25 && uv.x <= -18.75; }
// Coverage; `shade` tells the leaves of one card apart. `pixel`: size of a pixel on the card.
bool leafCardCovers(vec2 uv, float pixel, out float shade) {
    shade = 1.0;
    bool needles = uv.x < -21.5;
    vec2 c = vec2(uv.x + (needles ? 24.0 : 20.0), uv.y);
    if (needles) {
        float side = abs(c.x - 0.5), wide = 0.47 * (1.0 - 0.82 * c.y) * smoothstep(0.0, 0.10, c.y + 0.03);
        float twig = c.y * 8.0 - side * 7.0;
        if (side > wide * (0.86 + 0.14 * sin(floor(twig) * 2.4))) return false;
        if (pixel > 0.03 || side < 0.022) { shade = side < 0.022 ? 0.75 : 0.95; return true; }
        float across = abs(fract(twig) - 0.5) * 2.0;           // 0 on the twig, 1 between two
        float comb = abs(fract((side * 46.0 + floor(twig) * 0.37)) - 0.5) * 2.0; // needles along it
        shade = 1.12 - 0.35 * across;
        return across < 0.50 + 0.36 * comb;
    }
    vec2 g = c * 7.0, cell = floor(g);
    if (pixel > 0.045) return length(c - vec2(0.5)) < 0.40 + 0.05 * sin(atan(c.y - 0.5, c.x - 0.5) * 5.0);
    float best = -1.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            vec2 id = cell + vec2(x, y), h = leafCardHash(id + 3.0), at = id + 0.5 + (h - 0.5) * 0.8;
            vec2 from = at / 7.0 - vec2(0.5);
            if (dot(from, from) > 0.155 || h.x < best) continue;
            float turn = atan(at.y / 7.0 - 0.1, at.x / 7.0 - 0.5) + (h.y - 0.5) * 1.8;
            vec2 along = vec2(cos(turn), sin(turn)), d = g - at;
            float a = dot(d, along) / 0.92, b = abs(dot(d, vec2(-along.y, along.x)));
            if (abs(a) >= 1.0) continue;
            float edge = 0.46 * (1.0 - a * a) * (1.0 - 0.32 * a); // widest near the stalk, pointed tip
            if (b > edge) continue;
            best = h.x;
            shade = (0.82 + 0.34 * h.x) * (b < 0.05 ? 0.84 : 1.0);
        }
    return best >= 0.0;
}
// Bark of VegetationParams::smoothLimbs: u in [-28, -27] once around the limb, v along it in girths.
bool isBark(vec2 uv) { return uv.x >= -28.25 && uv.x <= -26.75; }
float barkNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    const float around = 14.0; // the pattern closes around the limb
    vec2 a = vec2(mod(i.x, around), i.y), b = vec2(mod(i.x + 1.0, around), i.y);
    return mix(mix(leafCardHash(a).x, leafCardHash(b).x, f.x), mix(leafCardHash(a + vec2(0.0, 1.0)).x, leafCardHash(b + vec2(0.0, 1.0)).x, f.x), f.y);
}
// Brightness: long ridges with dark fissures between them; `pixel` fades them out in the distance.
float barkShade(vec2 uv, float pixel) {
    vec2 p = vec2((uv.x + 28.0) * 14.0, uv.y * 3.2);
    float bend = barkNoise(vec2(p.x, p.y * 0.7) + vec2(0.0, 17.0)) - 0.5;
    float ridge = barkNoise(vec2(p.x, p.y)) * 0.7 + 0.3 * barkNoise(vec2(p.x, p.y * 3.0 + 40.0));
    float shade = mix(0.45, 1.22, smoothstep(0.28, 0.62, ridge + bend * 0.25));
    return mix(shade, 0.92, smoothstep(0.02, 0.09, pixel));
}
