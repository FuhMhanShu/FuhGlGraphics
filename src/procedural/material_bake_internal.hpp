#pragma once
// Internal: shared CPU bake helpers of the procedural material texture sets (building and
// street materials): periodic hash/value noise, seamless fBm, block/bond cells and bake(),
// which turns a texel function into albedo + height (POM convention, 1 = surface) + a
// tangent-space normal map. Every pattern wraps with the tile.

#include <fuhglgraphics/procedural/building_materials.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>

namespace fuhglgraphics::procedural::matbake {


inline std::uint32_t hash3(std::int32_t x, std::int32_t y, std::uint32_t s) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 0x8DA6B343u ^ static_cast<std::uint32_t>(y) * 0xD8163841u ^
                      (s + 0x9E3779B9u) * 0xCB1AB31Fu;
    h ^= h >> 13;
    h *= 0x85EBCA6Bu;
    h ^= h >> 16;
    return h;
}
inline float hashf(std::int32_t x, std::int32_t y, std::uint32_t s) { return (hash3(x, y, s) & 0xFFFFFFu) / 16777216.f; }

/// @brief Periodic value noise in [0,1): `period` lattice cells per tile in each axis.
inline float pnoise(float u, float v, int period, std::uint32_t seed) {
    const float x = u * period, y = v * period;
    const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
    const float fx = x - x0, fy = y - y0;
    const auto at = [&](int ix, int iy) {
        return hashf(((ix % period) + period) % period, ((iy % period) + period) % period, seed);
    };
    const float sx = fx * fx * (3.f - 2.f * fx), sy = fy * fy * (3.f - 2.f * fy);
    const float a = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * sx;
    const float b = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * sx;
    return a + (b - a) * sy;
}

/// @brief Periodic fBm (octaves double the period, so the tile stays seamless).
inline float pfbm(float u, float v, int period, int octaves, std::uint32_t seed) {
    float sum = 0.f, amp = 0.5f, norm = 0.f;
    for (int o = 0; o < octaves; ++o) {
        sum += pnoise(u, v, period << o, seed + static_cast<std::uint32_t>(o) * 101u) * amp;
        norm += amp;
        amp *= 0.5f;
    }
    return sum / norm;
}

inline float sat(float x) { return std::min(1.f, std::max(0.f, x)); }
inline float smooth(float e0, float e1, float x) {
    const float t = sat((x - e0) / (e1 - e0));
    return t * t * (3.f - 2.f * t);
}

/// @brief One texel of a material: color (linear-ish 0..1) + height (1 = surface).
struct Texel {
    fuhgl::math::Vec3 c{0.5f, 0.5f, 0.5f};
    float h = 1.f;
};

inline MaterialTextureSet bake(int size, fuhgl::math::Vec2 tile, float pomScale, float rough, float normalStrength,
                        const std::function<Texel(float, float)>& fn) {
    MaterialTextureSet t;
    t.size = std::max(8, size);
    t.tileMeters = tile;
    t.parallaxScale = pomScale;
    t.roughness = rough;
    const int n = t.size;
    std::vector<float> h(static_cast<std::size_t>(n) * n);
    t.albedo.resize(static_cast<std::size_t>(n) * n * 4);
    t.height.resize(t.albedo.size());
    t.normal.resize(t.albedo.size());
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const Texel tx = fn((x + 0.5f) / n, (y + 0.5f) / n);
            const std::size_t i = static_cast<std::size_t>(y) * n + x;
            h[i] = sat(tx.h);
            unsigned char* a = &t.albedo[i * 4];
            a[0] = static_cast<unsigned char>(sat(tx.c.x) * 255.f + 0.5f);
            a[1] = static_cast<unsigned char>(sat(tx.c.y) * 255.f + 0.5f);
            a[2] = static_cast<unsigned char>(sat(tx.c.z) * 255.f + 0.5f);
            a[3] = 255;
            const unsigned char hv = static_cast<unsigned char>(h[i] * 255.f + 0.5f);
            unsigned char* o = &t.height[i * 4];
            o[0] = o[1] = o[2] = hv;
            o[3] = 255;
        }
    // tangent-space normal from the wrapped height gradient (u = +x, v = +y)
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const auto at = [&](int xx, int yy) { return h[static_cast<std::size_t>((yy + n) % n) * n + (xx + n) % n]; };
            const float dx = (at(x + 1, y) - at(x - 1, y)) * normalStrength;
            const float dy = (at(x, y + 1) - at(x, y - 1)) * normalStrength;
            const fuhgl::math::Vec3 nn = fuhgl::math::normalize(fuhgl::math::Vec3{-dx, -dy, 1.f});
            unsigned char* o = &t.normal[(static_cast<std::size_t>(y) * n + x) * 4];
            o[0] = static_cast<unsigned char>((nn.x * 0.5f + 0.5f) * 255.f + 0.5f);
            o[1] = static_cast<unsigned char>((nn.y * 0.5f + 0.5f) * 255.f + 0.5f);
            o[2] = static_cast<unsigned char>((nn.z * 0.5f + 0.5f) * 255.f + 0.5f);
            o[3] = 255;
        }
    return t;
}

/// @brief Running-bond masonry cell lookup: cols x rows units per tile, odd rows shifted by
/// half a unit. Returns the cell id and the position inside the cell (0..1).
struct Cell {
    int cx, cy;
    float fx, fy;
};
inline Cell bond(float u, float v, int cols, int rows, float shift = 0.5f) {
    const float y = v * rows;
    const int cy = static_cast<int>(std::floor(y));
    const float x = u * cols - ((cy & 1) ? shift : 0.f);
    const int cx = static_cast<int>(std::floor(x));
    return {((cx % cols) + cols) % cols, ((cy % rows) + rows) % rows, x - std::floor(x), y - std::floor(y)};
}

/// @brief Bevelled block profile inside a cell: 1 on the face, falling to 0 in the joint.
inline float blockProfile(const Cell& c, float jointU, float jointV, float bevel) {
    const float du = std::min(c.fx, 1.f - c.fx), dv = std::min(c.fy, 1.f - c.fy);
    const float eu = smooth(jointU, jointU + bevel, du), ev = smooth(jointV, jointV + bevel, dv);
    return std::min(eu, ev);
}


} // namespace fuhglgraphics::procedural::matbake
