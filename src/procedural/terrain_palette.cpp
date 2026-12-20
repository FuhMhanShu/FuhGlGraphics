#include "fuhglgraphics/procedural/terrain_palette.hpp"

#include "fuhglgraphics/procedural/worldgen.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fuhglgraphics::procedural {

namespace {

using fuhgl::math::Vec3;

std::uint32_t cellHash(int x, int y, std::uint32_t seed) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 0x8DA6B343u ^ static_cast<std::uint32_t>(y) * 0xD8163841u ^ seed;
    h ^= h >> 13;
    h *= 0x9E3779B1u;
    h ^= h >> 16;
    return h;
}

} // namespace

Vec3 terrainAlbedoAt(const GeneratedWorld& w, int i, int j) {
    const int gw = w.gridW, gh = w.gridH;
    if (gw < 1 || gh < 1) return {0.45f, 0.5f, 0.35f};
    i = std::clamp(i, 0, gw - 1);
    j = std::clamp(j, 0, gh - 1);
    const std::size_t cell = static_cast<std::size_t>(i) + static_cast<std::size_t>(gw) * static_cast<std::size_t>(j);
    const float variation = 0.92f + 0.16f * ((cellHash(i, j, 99u) & 0xffu) / 255.f);
    if (w.splatmap.size() < (cell + 1) * 4 || w.heightmap.size() <= cell) {
        const float t = cell < w.heightmap.size() ? std::clamp(w.heightmap[cell], 0.f, 1.f) : 0.5f;
        return (Vec3{0.20f, 0.17f, 0.13f} * (1.f - t) + Vec3{0.62f, 0.60f, 0.56f} * t) * variation;
    }
    const Vec3 rock{0.42f, 0.40f, 0.38f}, sand{0.62f, 0.55f, 0.40f}, snow{0.92f, 0.94f, 0.98f}, mud{0.16f, 0.13f, 0.10f};
    struct BiomeColor {
        float t, h;
        Vec3 c;
    };
    static const BiomeColor biomes[] = {
        {0.90f, 0.15f, {0.76f, 0.66f, 0.42f}}, // desert
        {0.55f, 0.30f, {0.30f, 0.46f, 0.16f}}, // grassland
        {0.50f, 0.65f, {0.16f, 0.36f, 0.14f}}, // forest
        {0.85f, 0.80f, {0.10f, 0.30f, 0.12f}}, // jungle
        {0.20f, 0.60f, {0.14f, 0.28f, 0.18f}}, // taiga
        {0.10f, 0.25f, {0.45f, 0.44f, 0.40f}}, // tundra
    };
    const unsigned char* s = &w.splatmap[cell * 4];
    const float r = s[0] / 255.f, g = s[1] / 255.f, b = s[2] / 255.f, a = s[3] / 255.f;
    Vec3 veg{0.24f, 0.42f, 0.15f};
    if (w.temperature.size() > cell && w.humidity.size() > cell) {
        const float t = w.temperature[cell], h = w.humidity[cell];
        float wsum = 0.f;
        Vec3 acc{0.f, 0.f, 0.f};
        for (const BiomeColor& bc : biomes) {
            const float dt = t - bc.t, dh = h - bc.h;
            const float wgt = std::max(0.f, 1.f - (dt * dt + dh * dh) / 0.2f);
            acc = acc + bc.c * (wgt * wgt);
            wsum += wgt * wgt;
        }
        if (wsum > 1e-5f) veg = acc * (1.f / wsum);
    }
    // era look of the living ground: medieval = worked farmland (warmer, yellower green), antique =
    // Mediterranean (dry ochre grass, olive green); Modern is untouched
    if (w.era == Era::Medieval) veg = veg * Vec3{1.12f, 1.0f, 0.78f};
    else if (w.era == Era::Antique) veg = veg * 0.55f + Vec3{0.62f, 0.55f, 0.30f} * 0.45f;
    Vec3 rockC = rock;
    if (g > 0.01f) { // sediment strata: bands warped by noise, keyed on the world height
        const float worldY = w.heightmap[cell] * w.heightScale;
        const float n = (cellHash(i * 3, j * 3, 77u) & 0xffu) / 255.f;
        rockC = rock * (0.72f + 0.28f * std::sin(worldY * 1.8f + n * 6.2831f));
    }
    const float sum = std::max(0.0001f, r + g + b + a);
    Vec3 c = (veg * r + rockC * g + sand * b + snow * a) * (1.f / sum);
    if (w.pondMask.size() > cell && w.pondMask[cell]) c = c * 0.3f + mud * 0.7f;
    c = c * variation;
    return {std::min(1.f, c.x), std::min(1.f, c.y), std::min(1.f, c.z)};
}

} // namespace fuhglgraphics::procedural
