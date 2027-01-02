#include "fuhglgraphics/character/human_look.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace fuhglgraphics::character {
namespace {
using fuhgl::math::Vec3;

Vec3 mix(const Vec3& a, const Vec3& b, float t) { return a * (1.f - t) + b * t; }
Vec3 times(const Vec3& a, const Vec3& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
float step(float a, float b, float x) { const float t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3.f - 2.f * t); }

std::uint32_t hash(std::uint32_t x, std::uint32_t y, std::uint32_t seed) {
    std::uint32_t h = x * 374761393u + y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
float unit(std::uint32_t h) { return static_cast<float>(h & 0xffffffu) * (1.f / 16777216.f); }

/// Smooth noise with `cells` cells across the picture, 0..1.
float noise(float u, float v, float cells, std::uint32_t seed) {
    const float x = u * cells, y = v * cells;
    const float fx0 = std::floor(x), fy0 = std::floor(y);
    const auto xi = static_cast<std::uint32_t>(fx0), yi = static_cast<std::uint32_t>(fy0);
    float fx = x - fx0, fy = y - fy0;
    fx = fx * fx * (3.f - 2.f * fx); fy = fy * fy * (3.f - 2.f * fy);
    const float a = unit(hash(xi, yi, seed)), b = unit(hash(xi + 1, yi, seed)), c = unit(hash(xi, yi + 1, seed)), d = unit(hash(xi + 1, yi + 1, seed));
    return (a + (b - a) * fx) * (1.f - fy) + (c + (d - c) * fx) * fy;
}

/// Round spots: distance to the nearest of one random point per cell, as a share of the cell.
float spots(float u, float v, float cells, std::uint32_t seed, float& strength) {
    const float x = u * cells, y = v * cells;
    const int xi = static_cast<int>(x), yi = static_cast<int>(y);
    float best = 9.f;
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
            const auto cx = static_cast<std::uint32_t>(xi + i + 1), cy = static_cast<std::uint32_t>(yi + j + 1);
            const std::uint32_t h = hash(cx, cy, seed);
            const float dx = static_cast<float>(xi + i) + unit(h) - x, dy = static_cast<float>(yi + j) + unit(h * 2654435761u) - y;
            const float d = dx * dx + dy * dy;
            if (d < best) { best = d; strength = unit(hash(cy, cx, seed + 7u)); }
        }
    return std::sqrt(best);
}

/// Bilinear sample of an RGB(A)8 picture.
std::array<float, 4> sample(const io::GltfImage& image, float u, float v) {
    const float x = std::clamp(u * static_cast<float>(image.width) - 0.5f, 0.f, static_cast<float>(image.width - 1));
    const float y = std::clamp(v * static_cast<float>(image.height) - 0.5f, 0.f, static_cast<float>(image.height - 1));
    const int x0 = static_cast<int>(x), y0 = static_cast<int>(y), x1 = std::min(x0 + 1, image.width - 1), y1 = std::min(y0 + 1, image.height - 1);
    const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
    std::array<float, 4> out{};
    for (std::size_t c = 0; c < 4; ++c) {
        const auto at = [&](int i, int j) { return static_cast<float>(image.rgba[(static_cast<std::size_t>(j) * static_cast<std::size_t>(image.width) + static_cast<std::size_t>(i)) * 4 + c]); };
        out[c] = ((at(x0, y0) * (1.f - fx) + at(x1, y0) * fx) * (1.f - fy) + (at(x0, y1) * (1.f - fx) + at(x1, y1) * fx) * fy) * (1.f / 255.f);
    }
    return out;
}
} // namespace

Vec3 humanSkinColor(float skinTone, float undertone) {
    static const std::array<Vec3, 5> ramp{Vec3{0.78f, 0.52f, 0.42f}, Vec3{0.64f, 0.38f, 0.27f}, Vec3{0.44f, 0.235f, 0.14f}, Vec3{0.20f, 0.096f, 0.054f}, Vec3{0.072f, 0.036f, 0.023f}};
    const float t = std::clamp(skinTone, 0.f, 1.f) * 4.f;
    const int i = std::min(static_cast<int>(t), 3);
    const Vec3 c = mix(ramp[static_cast<std::size_t>(i)], ramp[static_cast<std::size_t>(i + 1)], t - static_cast<float>(i));
    const float w = std::clamp(undertone, -1.f, 1.f);
    return {c.x, c.y * (1.f + 0.07f * w), c.z * (1.f - 0.14f * w)};
}

bool paintHumanSkin(const HumanBase& base, const HumanLook& look, int size, std::vector<std::uint8_t>& rgba, std::string* err) {
    const io::GltfImage* masks = base.image("skin_masks");
    const io::GltfImage* surface = base.image("skin_surface");
    if (!masks || !surface || size < 64 || size > 4096) {
        if (err) *err = masks && surface ? "skin picture: size must be 64..4096" : "base human: no skin masks";
        return false;
    }
    const Vec3 skin = humanSkinColor(look.skinTone, look.undertone);
    const float dark = std::clamp(look.skinTone, 0.f, 1.f);
    const Vec3 flushed = times(skin, {1.06f, 0.66f - 0.1f * (1.f - dark), 0.64f});
    const Vec3 lipColor = mix(times(skin, {0.98f, 0.70f, 0.68f}), times(skin, {0.86f, 0.36f, 0.38f}), std::clamp(look.lips, 0.f, 1.f));
    const Vec3 freckle = times(skin, {0.62f, 0.45f, 0.34f});
    const Vec3 hair = look.hairColor;
    const float inv = 1.f / static_cast<float>(size);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) * inv, v = (static_cast<float>(y) + 0.5f) * inv;
            const auto m = sample(*masks, u, v);
            const auto s = sample(*surface, u, v);
            const float broad = noise(u, v, 38.f, look.seed), patch = noise(u, v, 150.f, look.seed + 1u), fine = noise(u, v, 1400.f, look.seed + 2u);
            const float pores = noise(u, v, 900.f, 31u), lines = noise(u * 3.f, v, 620.f, 32u);
            Vec3 c = skin * (0.93f + 0.09f * broad + 0.05f * patch);
            c = mix(c, flushed, std::clamp(s[1] * look.flush * (0.75f + 0.5f * broad) + 0.10f * (patch - 0.5f), 0.f, 1.f));
            if (look.freckles > 0.f) {
                float strength = 0.f;
                const float d = spots(u, v, 260.f, look.seed + 3u, strength);
                const float where = 0.35f + 1.3f * s[1];
                c = mix(c, freckle, step(0.34f, 0.12f, d) * std::clamp(look.freckles * where, 0.f, 1.f) * step(0.75f - 0.6f * look.freckles, 1.f, strength) * 0.8f);
            }
            if (look.wrinkles > 0.f) {
                float strength = 0.f;
                const float d = spots(u, v, 60.f, look.seed + 4u, strength);
                c = mix(c, freckle, step(0.24f, 0.05f, d) * step(1.f - 0.30f * look.wrinkles, 1.f, strength) * 0.35f);
                c = c * (1.f - 0.10f * look.wrinkles * (broad - 0.3f));
            }
            c = mix(c, lipColor, m[0]);
            // creases and covered places: light that bounces between skin is red
            const float open = s[0];
            c = times(c, {0.55f + 0.45f * open, 0.42f + 0.58f * open, 0.40f + 0.60f * open});
            const float strand = step(0.30f, 0.62f, noise(u * 1.5f, v, 700.f, 33u) * 0.5f + fine * 0.5f);
            c = mix(c, hair, std::clamp(m[1] * look.brows * (0.62f + 0.45f * strand), 0.f, 0.95f));
            c = mix(c, hair, std::clamp(m[2] * look.beard * (0.35f + 0.55f * fine), 0.f, 0.85f));
            c = mix(c, hair * 0.8f, std::clamp(m[3] * look.scalp, 0.f, 1.f) * 0.92f);
            c = mix(c, {0.012f, 0.008f, 0.007f}, s[2] * 0.75f);
            float height = 0.5f + 0.22f * (pores - 0.5f) + 0.10f * (fine - 0.5f);
            height += m[0] * 0.45f * (lines - 0.5f) + m[1] * look.brows * 0.35f * (strand - 0.3f);
            std::uint8_t* to = &out[(static_cast<std::size_t>(y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x)) * 4];
            const auto byte = [](float f) { return static_cast<std::uint8_t>(std::clamp(f, 0.f, 1.f) * 255.f + 0.5f); };
            to[0] = byte(std::sqrt(std::max(c.x, 0.f)));
            to[1] = byte(std::sqrt(std::max(c.y, 0.f)));
            to[2] = byte(std::sqrt(std::max(c.z, 0.f)));
            to[3] = byte(height);
        }
    rgba = std::move(out);
    return true;
}

bool paintHumanEyes(const HumanBase& base, const Vec3& iris, std::vector<std::uint8_t>& rgba, int& width, int& height, std::string* err) {
    const io::GltfImage* eyes = base.image("eyes");
    if (!eyes || eyes->rgba.size() < static_cast<std::size_t>(eyes->width) * static_cast<std::size_t>(eyes->height) * 4) {
        if (err) *err = "base human: no picture of the eyes";
        return false;
    }
    std::vector<std::uint8_t> out = eyes->rgba;
    // the two irises of the picture, as shares of its size
    static constexpr float centers[2][2] = {{0.7065f, 0.2975f}, {0.2910f, 0.7100f}};
    constexpr float radius = 0.117f;
    for (int y = 0; y < eyes->height; ++y)
        for (int x = 0; x < eyes->width; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(eyes->width), v = (static_cast<float>(y) + 0.5f) / static_cast<float>(eyes->height);
            std::uint8_t* p = &out[(static_cast<std::size_t>(y) * static_cast<std::size_t>(eyes->width) + static_cast<std::size_t>(x)) * 4];
            float in = 0.f, r = 1.f;
            for (const auto& c : centers) {
                const float d = std::sqrt((u - c[0]) * (u - c[0]) + (v - c[1]) * (v - c[1])) / radius;
                if (step(1.f, 0.94f, d) > in) { in = step(1.f, 0.94f, d); r = d; }
            }
            // white of the eye: the picture is made for a brighter light than ours
            const auto white = [&](std::uint8_t b) { return std::min(1.f, static_cast<float>(b) / 255.f * 1.12f); };
            Vec3 color{white(p[0]), white(p[1]), white(p[2])};
            if (in > 0.f) {
                const float fiber = std::clamp((static_cast<float>(p[0]) * 0.5f + static_cast<float>(p[1]) + static_cast<float>(p[2])) / 160.f, 0.f, 1.f);
                const float ring = step(1.f, 0.80f, r) * step(0.30f, 0.36f, r), bright = (0.55f + 0.9f * fiber) * (0.25f + 0.75f * ring) * step(0.30f, 0.33f, r);
                const Vec3 shown{std::sqrt(std::max(iris.x, 0.f)) * bright, std::sqrt(std::max(iris.y, 0.f)) * bright, std::sqrt(std::max(iris.z, 0.f)) * bright};
                color = mix(color, shown, in);
            }
            const auto byte = [](float f) { return static_cast<std::uint8_t>(std::clamp(f, 0.f, 1.f) * 255.f + 0.5f); };
            p[0] = byte(color.x); p[1] = byte(color.y); p[2] = byte(color.z); p[3] = 255;
        }
    rgba = std::move(out);
    width = eyes->width;
    height = eyes->height;
    return true;
}

} // namespace fuhglgraphics::character
