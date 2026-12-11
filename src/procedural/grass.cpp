// G37 grass tufts + world scatter (see include/fuhglgraphics/procedural/grass.hpp).

#include <fuhglgraphics/procedural/grass.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <fuhglgraphics/math/deterministic.hpp>

namespace dmath = fuhglgraphics::math::dmath; // P3: libm-free transcendentals

namespace fuhglgraphics::procedural {

namespace {

using fuhgl::math::Vec3;

struct Rng {
    std::uint32_t state;
    explicit Rng(std::uint32_t seed) : state(seed) {}
    std::uint32_t next() {
        state += 0x9E3779B9u;
        std::uint32_t z = state;
        z = (z ^ (z >> 16)) * 0x21F0AAADu;
        z = (z ^ (z >> 15)) * 0x735A2D97u;
        return z ^ (z >> 15);
    }
    float nextf() { return static_cast<float>(next() * (1.0 / 4294967296.0)); }
    float range(float a, float b) { return a + (b - a) * nextf(); }
};

float hash01(int x, int z, std::uint32_t s) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 0x8DA6B343u ^ static_cast<std::uint32_t>(z) * 0xD8163841u ^
                      (s + 0x9E3779B9u) * 0xCB1AB31Fu;
    h ^= h >> 13;
    h *= 0x85EBCA6Bu;
    h ^= h >> 16;
    return (h & 0xFFFFFFu) / 16777216.f;
}

void pushV(fuhgl::render::MeshData& md, const Vec3& p, const Vec3& n, const Vec3& c, float u, float v) {
    const float vals[11] = {p.x, p.y, p.z, n.x, n.y, n.z, c.x, c.y, c.z, u, v};
    md.vertices.insert(md.vertices.end(), vals, vals + 11);
}

struct Palette {
    Vec3 root, tip;
    float hMin, hMax, width;
    float blossom; ///< probability of a blossom per blade (meadow flowers)
};

Palette paletteFor(GrassKind k) {
    switch (k) {
        case GrassKind::Lush: return {{0.06f, 0.20f, 0.05f}, {0.30f, 0.58f, 0.16f}, 0.45f, 0.75f, 0.05f, 0.f};
        case GrassKind::Dry: return {{0.30f, 0.26f, 0.12f}, {0.78f, 0.68f, 0.38f}, 0.14f, 0.32f, 0.035f, 0.f};
        case GrassKind::Alpine: return {{0.08f, 0.18f, 0.10f}, {0.34f, 0.48f, 0.30f}, 0.10f, 0.22f, 0.04f, 0.08f};
        case GrassKind::Meadow:
        default: return {{0.10f, 0.26f, 0.06f}, {0.48f, 0.66f, 0.22f}, 0.26f, 0.48f, 0.045f, 0.12f};
    }
}

} // namespace

GrassKind grassKindFor(const EcoEnvironment& eco) {
    if (eco.temperature < 0.3f) return GrassKind::Alpine;
    if (eco.humidity < 0.33f) return GrassKind::Dry;
    if (eco.humidity > 0.62f && eco.temperature > 0.5f) return GrassKind::Lush;
    return GrassKind::Meadow;
}

fuhgl::render::MeshData makeGrassTuft(GrassKind kind, unsigned seed, int blades) {
    fuhgl::render::MeshData md;
    const Palette pal = paletteFor(kind);
    Rng rng(seed ^ 0x6A55u);
    const Vec3 up{0.f, 1.f, 0.f};
    const int segs = 4;
    for (int b = 0; b < std::max(1, blades); ++b) {
        const float a = 2.f * fuhgl::math::kPi * (b + rng.nextf() * 0.7f) / blades;
        const Vec3 out{dmath::cos(a), 0.f, dmath::sin(a)};
        const Vec3 side{-out.z, 0.f, out.x};
        const float h = rng.range(pal.hMin, pal.hMax);
        const float lean = rng.range(0.15f, 0.55f) * h; // blades lean outwards and curve over
        const Vec3 base = out * rng.range(0.0f, 0.12f); // a clump, not a single point
        const float w = pal.width * rng.range(0.75f, 1.25f);
        const float tone = rng.range(0.85f, 1.1f);
        // some blades are older / drying: their upper half turns toward straw
        const float dry = rng.nextf() < 0.14f ? rng.range(0.35f, 0.8f) : 0.f;
        const Vec3 straw{0.62f, 0.55f, 0.30f};
        const float hue = rng.range(-0.05f, 0.05f); // slight yellow / blue-green shift per blade
        for (int side2 = 0; side2 < 2; ++side2) { // double-sided (back faces are culled)
            const std::uint32_t b0 = static_cast<std::uint32_t>(md.vertexCount());
            for (int s = 0; s <= segs; ++s) {
                const float t = static_cast<float>(s) / segs;
                // normal of the curved blade at t (cross(tangent, side)), bent a little toward +y
                // for soft lighting; a tip that curves over faces down on its front side
                const Vec3 tangent = out * (2.f * lean * t) + up * (h * (1.f - 0.36f * t * (lean / h)));
                Vec3 geo = fuhgl::math::normalize(fuhgl::math::cross(tangent, side));
                if (side2 == 1) geo = -geo;
                Vec3 n = fuhgl::math::normalize(geo + up * 0.35f);
                const float along = fuhgl::math::dot(n, geo);
                if (along < 0.2f) n = fuhgl::math::normalize(n + geo * (0.25f - along));
                const Vec3 c = base + out * (lean * t * t) + up * (h * (t - 0.18f * t * t * (lean / h)));
                const float hw = w * (1.f - t) * 0.5f + 0.002f;
                // darker at the root (the clump shades itself), lighter + drier toward the tip
                Vec3 col = (pal.root * 0.7f + (pal.tip - pal.root * 0.7f) * std::sqrt(t)) * tone;
                col = col + (straw * tone - col) * (dry * t * t);
                // the sward shades itself: deep between the blades little sky and sun reach
                const float occl = 0.38f + 0.62f * t;
                col = {col.x * (1.f + hue) * occl, col.y * occl, col.z * (1.f - hue) * occl};
                pushV(md, c - side * hw, n, col, 0.f, t);
                pushV(md, c + side * hw, n, col, 1.f, t);
            }
            for (int s = 0; s < segs; ++s) {
                const std::uint32_t i0 = b0 + 2 * s;
                // CCW toward the side's normal (front: +out, back: -out), so back-face culling
                // keeps the copy that faces the camera
                if (side2 == 0) {
                    md.indices.insert(md.indices.end(), {i0, i0 + 3, i0 + 1, i0, i0 + 2, i0 + 3});
                } else {
                    md.indices.insert(md.indices.end(), {i0, i0 + 1, i0 + 3, i0, i0 + 3, i0 + 2});
                }
            }
        }
        // meadow / alpine flowers: a small colored star at some blade tips
        if (rng.nextf() < pal.blossom) {
            static const Vec3 colors[4] = {{0.95f, 0.92f, 0.85f}, {0.95f, 0.80f, 0.15f}, {0.65f, 0.35f, 0.85f}, {0.92f, 0.30f, 0.28f}};
            const Vec3 bc = colors[rng.next() % 4u];
            const Vec3 tipPos = base + out * lean + up * (h * 0.95f);
            const float r = 0.025f;
            for (int k = 0; k < 2; ++k) {
                const Vec3 ax = k == 0 ? out : side;
                const std::uint32_t b0 = static_cast<std::uint32_t>(md.vertexCount());
                pushV(md, tipPos - ax * r, up, bc, 0.f, 1.f);
                pushV(md, tipPos + Vec3{0.f, r * 0.6f, 0.f}, up, bc, 0.5f, 1.f);
                pushV(md, tipPos + ax * r, up, bc, 1.f, 1.f);
                md.indices.insert(md.indices.end(), {b0, b0 + 1, b0 + 2, b0, b0 + 2, b0 + 1});
            }
        }
    }
    return md;
}

GrassField scatterGrass(const GeneratedWorld& w, const GrassParams& p) {
    GrassField field;
    if (w.gridW < 2 || w.heightmap.empty() || w.splatmap.size() < w.heightmap.size() * 4) return field;
    const int g = w.gridW;
    const float half = w.sizeX * 0.5f;
    const auto idxAt = [&](float x, float z) {
        const float u = std::min(1.f, std::max(0.f, x / w.sizeX + 0.5f)) * (g - 1);
        const float v = std::min(1.f, std::max(0.f, z / w.sizeZ + 0.5f)) * (g - 1);
        return static_cast<std::size_t>(u + 0.5f) + g * static_cast<std::size_t>(v + 0.5f);
    };
    // tree crowns as a coarse shade hash (cell = shade radius)
    const float cs = std::max(0.5f, p.treeShadeRadius);
    const int hn = static_cast<int>(std::ceil(w.sizeX / cs)) + 1;
    std::vector<std::vector<fuhgl::math::Vec2>> shadeGrid(static_cast<std::size_t>(hn) * hn);
    for (const auto& t : w.trees) {
        const int cx = std::min(hn - 1, std::max(0, static_cast<int>((t.position.x + half) / cs)));
        const int cz = std::min(hn - 1, std::max(0, static_cast<int>((t.position.z + half) / cs)));
        shadeGrid[static_cast<std::size_t>(cx) + hn * cz].push_back({t.position.x, t.position.z});
    }
    const auto shadeAt = [&](float x, float z) {
        const int cx = static_cast<int>((x + half) / cs), cz = static_cast<int>((z + half) / cs);
        float s = 0.f;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const int qx = cx + dx, qz = cz + dz;
                if (qx < 0 || qz < 0 || qx >= hn || qz >= hn) continue;
                for (const auto& tp : shadeGrid[static_cast<std::size_t>(qx) + hn * qz]) {
                    const float d = dmath::hypot(tp.x - x, tp.y - z);
                    s = std::max(s, 1.f - std::min(1.f, d / cs));
                }
            }
        return s;
    };

    const GrassKind kinds[4] = {GrassKind::Meadow, GrassKind::Lush, GrassKind::Dry, GrassKind::Alpine};
    const char* names[4] = {"meadow", "lush", "dry", "alpine"};
    std::vector<GrassLayer> layers(4);
    for (int k = 0; k < 4; ++k) {
        layers[k].kind = kinds[k];
        layers[k].name = names[k];
    }

    std::vector<GrassFocus> focus = p.focus;
    if (focus.empty()) focus.push_back({{0.f, 0.f}, half * 1.5f}); // whole world
    // keep the expected tuft count within maxTufts by thinning uniformly (a hard stop in the
    // row-major loop would leave the far rows bare)
    double area = 0.0;
    for (const auto& f : focus) area += std::min(3.14159 * f.radius * f.radius, 4.0 * half * half);
    area = std::min(area, 4.0 * half * half);
    const float density = std::min(p.density, static_cast<float>(p.maxTufts / std::max(1.0, area * 0.5)));
    const float cell = 1.f / std::sqrt(std::max(0.01f, density));
    std::size_t total = 0;
    for (std::size_t fi = 0; fi < focus.size() && total < static_cast<std::size_t>(p.maxTufts); ++fi) {
        const GrassFocus& f = focus[fi];
        const int i0 = static_cast<int>(std::floor((std::max(-half, f.center.x - f.radius) + half) / cell));
        const int i1 = static_cast<int>(std::ceil((std::min(half, f.center.x + f.radius) + half) / cell));
        const int j0 = static_cast<int>(std::floor((std::max(-half, f.center.y - f.radius) + half) / cell));
        const int j1 = static_cast<int>(std::ceil((std::min(half, f.center.y + f.radius) + half) / cell));
        for (int j = j0; j < j1 && total < static_cast<std::size_t>(p.maxTufts); ++j)
            for (int i = i0; i < i1 && total < static_cast<std::size_t>(p.maxTufts); ++i) {
                // jittered grid sample (deterministic per cell, independent of the focus order)
                const float x = -half + (i + hash01(i, j, p.seed)) * cell;
                const float z = -half + (j + hash01(i, j, p.seed + 17u)) * cell;
                const float df = dmath::hypot(x - f.center.x, z - f.center.y);
                if (df > f.radius) continue;
                bool earlier = false; // cell already covered by an earlier focus disc
                for (std::size_t e = 0; e < fi && !earlier; ++e)
                    earlier = dmath::hypot(x - focus[e].center.x, z - focus[e].center.y) <= focus[e].radius;
                if (earlier) continue;
                if (std::fabs(x) > half * 0.98f || std::fabs(z) > half * 0.98f) continue;
                const float y = w.heightAt(x, z);
                if (y < w.waterLevelWorld + 0.12f) continue;
                const std::size_t ci = idxAt(x, z);
                float suit = w.splatmap[ci * 4 + 0] / 255.f;                // grass weight (0 on roads/pads/plates)
                suit = (suit - 0.25f) / 0.75f;
                if (suit <= 0.f) continue;
                suit *= 1.f - 0.75f * shadeAt(x, z);                         // thin in the canopy shade
                suit *= 1.f - std::max(0.f, (df / f.radius - 0.8f) / 0.2f);  // soft focus edge
                if (hash01(i, j, p.seed + 33u) > suit) continue;
                EcoEnvironment eco;
                eco.temperature = w.temperature.empty() ? 0.55f : w.temperature[ci];
                eco.humidity = w.humidity.empty() ? 0.5f : w.humidity[ci];
                const int k = static_cast<int>(grassKindFor(eco));
                const float yaw = hash01(i, j, p.seed + 51u) * 2.f * fuhgl::math::kPi;
                // vigor: wetter -> bigger tufts; plus per-tuft variation
                const float vigor = 0.7f + 0.5f * eco.humidity * (0.6f + 0.8f * hash01(i, j, p.seed + 77u));
                const float sx = vigor * (0.9f + 0.4f * hash01(i, j, p.seed + 91u));
                layers[static_cast<std::size_t>(k)].transforms.push_back(
                    fuhgl::math::translate({x, y - 0.02f, z}) * fuhgl::math::rotateY(yaw) *
                    fuhgl::math::scale({sx, vigor, sx}));
                ++total;
            }
    }
    for (int k = 0; k < 4; ++k) {
        if (layers[k].transforms.empty()) continue;
        layers[k].tuft = makeGrassTuft(kinds[k], p.seed + static_cast<unsigned>(k) * 7u);
        field.layers.push_back(std::move(layers[k]));
    }
    field.total = total;
    return field;
}

} // namespace fuhglgraphics::procedural
