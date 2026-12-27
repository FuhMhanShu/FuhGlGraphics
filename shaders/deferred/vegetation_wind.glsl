// P4 vegetation wind (Effect::VegetationWind) -- twin of render/vegetation_wind.hpp
uniform float uVegWindBend;   // per draw: 0 = rigid
uniform vec4 uVegWind;        // dir.x, dir.y (XZ), amount, time (s)
uniform float uVegWindPrevT;  // previous frame time (motion vectors)
uniform vec4 uVegWindShape;   // gustScale, gustSpeed, gustAmount, flutter
uniform vec4 uVegPush[8];      // figures: position of the feet, radius
uniform int uVegPushCount;
vec3 vegWindOffset(vec3 wp, vec3 origin, float bend, float t) {
    float h = max(wp.y - origin.y, 0.0);
    float amount = uVegWind.z;
    bool pushed = uVegPushCount > 0 && bend >= 0.2;
    if (h <= 0.0 || bend <= 0.0 || (amount <= 0.0 && !pushed)) return vec3(0.0);
    const float twoPi = 6.2831853;
    vec2 dir = uVegWind.xy;
    float k = bend * h * h / (1.0 + h);
    float along = origin.x * dir.x + origin.z * dir.y;
    float gustWave = 0.5 + 0.5 * sin(twoPi * (along * uVegWindShape.x - t * uVegWindShape.y));
    float gust = 1.0 - uVegWindShape.z + uVegWindShape.z * gustWave;
    float plantPhase = fract(origin.x * 0.1731 + origin.z * 0.2417) * twoPi;
    float sway = 0.25 * sin(t * 1.9 + plantPhase);
    float mainBend = amount * gust * (1.0 + sway);
    float fl = uVegWindShape.w * amount * gust * sin(t * 7.3 + plantPhase + dot(wp, vec3(2.3, 1.7, 3.1)));
    vec2 o = vec2(dir.x * mainBend - dir.y * fl, dir.y * mainBend + dir.x * fl) * k;
    if (pushed)
        for (int i = 0; i < uVegPushCount; ++i) {
            vec2 d = wp.xz - uVegPush[i].xz;
            float away = length(d), r = uVegPush[i].w;
            if (away < r && abs(wp.y - uVegPush[i].y) < 4.0) o += d * ((r - away) * min(h, 1.0) * 0.8 / max(away, 0.05));
        }
    float hor = length(o);
    float maxHor = 0.85 * h;
    if (hor > maxHor) {
        o *= maxHor / hor;
        hor = maxHor;
    }
    return vec3(o.x, -hor * hor / (2.0 * max(h, 0.05)), o.y);
}
