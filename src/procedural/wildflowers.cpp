// Wild flowers (see include/fuhglgraphics/procedural/wildflowers.hpp).

#include <fuhglgraphics/procedural/wildflowers.hpp>

#include <fuhglgraphics/math/deterministic.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <utility>

namespace dmath = fuhglgraphics::math::dmath;

namespace fuhglgraphics::procedural {
namespace {
using fuhgl::math::Vec3;
using fuhgl::render::MeshData;

float hash01(int x, int z, std::uint32_t s) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 0x8DA6B343u ^ static_cast<std::uint32_t>(z) * 0xD8163841u ^ (s + 0x9E3779B9u) * 0xCB1AB31Fu;
    h ^= h >> 13; h *= 0x85EBCA6Bu; h ^= h >> 16;
    return static_cast<float>(h & 0xFFFFFFu) / 16777216.f;
}

float noise(float x, float z, std::uint32_t seed) { // smooth, 0..1
    const float fx = std::floor(x), fz = std::floor(z);
    const int ix = static_cast<int>(fx), iz = static_cast<int>(fz);
    float u = x - fx, v = z - fz;
    u = u * u * (3.f - 2.f * u); v = v * v * (3.f - 2.f * v);
    const float a = hash01(ix, iz, seed), b = hash01(ix + 1, iz, seed), c = hash01(ix, iz + 1, seed), d = hash01(ix + 1, iz + 1, seed);
    return (a + (b - a) * u) * (1.f - v) + (c + (d - c) * u) * v;
}

std::uint32_t vertex(MeshData& md, const Vec3& p, const Vec3& n, const Vec3& c) {
    for (const float f : {p.x, p.y, p.z, n.x, n.y, n.z, c.x, c.y, c.z, 0.f, 0.f}) md.vertices.push_back(f);
    return static_cast<std::uint32_t>(md.vertexCount() - 1);
}

/// Open blossom: petals as a star around a centre that lies `cup` below the rim; seen from both sides.
void blossom(MeshData& md, const Vec3& at, const Vec3& axis, float radius, float inner, float cup, int petals, const Vec3& rim, const Vec3& middle, float turn) {
    const Vec3 x = fuhgl::math::normalize(fuhgl::math::cross(axis, Vec3{0.31f, 0.1f, 0.95f})), z = fuhgl::math::cross(x, axis);
    const Vec3 n = fuhgl::math::normalize(axis + Vec3{0.f, 1.f, 0.f});
    const std::uint32_t mid = vertex(md, at, n, middle);
    const std::uint32_t first = mid + 1;
    for (int i = 0; i < 2 * petals; ++i) {
        const float a = turn + fuhgl::math::kPi * static_cast<float>(i) / static_cast<float>(petals), r = i % 2 == 0 ? radius : inner;
        vertex(md, at + x * (r * dmath::cos(a)) + z * (r * dmath::sin(a)) + axis * (cup * r / radius), n, i % 2 == 0 ? rim : rim * 0.72f);
    }
    for (int i = 0; i < 2 * petals; ++i) {
        const std::uint32_t a = first + static_cast<std::uint32_t>(i), b = first + static_cast<std::uint32_t>((i + 1) % (2 * petals));
        md.indices.insert(md.indices.end(), {mid, a, b, mid, b, a});
    }
}

struct Look { Vec3 petal, second, middle; float low, high, radius, inner, cup; int petals; };
Look lookOf(WildflowerKind kind) {
    switch (kind) {
        case WildflowerKind::Poppy: return {{0.93f, 0.13f, 0.07f}, {0.98f, 0.27f, 0.10f}, {0.10f, 0.04f, 0.06f}, 0.42f, 0.66f, 0.105f, 0.085f, 0.045f, 4};
        case WildflowerKind::Cornflower: return {{0.20f, 0.36f, 0.95f}, {0.36f, 0.42f, 0.98f}, {0.26f, 0.10f, 0.52f}, 0.45f, 0.70f, 0.085f, 0.040f, 0.020f, 7};
        case WildflowerKind::Buttercup: return {{0.99f, 0.82f, 0.08f}, {0.99f, 0.72f, 0.05f}, {0.80f, 0.62f, 0.10f}, 0.34f, 0.56f, 0.070f, 0.055f, 0.035f, 5};
        case WildflowerKind::Bellflower: return {{0.56f, 0.30f, 0.90f}, {0.70f, 0.42f, 0.94f}, {0.36f, 0.16f, 0.62f}, 0.50f, 0.76f, 0.055f, 0.036f, 0.060f, 5};
        case WildflowerKind::Clover: return {{0.94f, 0.42f, 0.66f}, {0.98f, 0.60f, 0.76f}, {0.80f, 0.26f, 0.52f}, 0.30f, 0.46f, 0.060f, 0.045f, -0.040f, 6};
        case WildflowerKind::Daisy:
        default: return {{0.98f, 0.97f, 0.92f}, {0.98f, 0.93f, 0.95f}, {0.98f, 0.76f, 0.10f}, 0.32f, 0.54f, 0.090f, 0.050f, 0.004f, 8};
    }
}
} // namespace

const char* wildflowerName(WildflowerKind kind) {
    static const char* const names[] = {"daisy", "poppy", "cornflower", "buttercup", "bellflower", "clover"};
    const int i = static_cast<int>(kind);
    return i >= 0 && i < static_cast<int>(WildflowerKind::Count) ? names[i] : nullptr;
}

MeshData makeWildflowers(WildflowerKind kind, unsigned seed, bool fine) {
    MeshData md;
    const Look look = lookOf(kind);
    const int id = static_cast<int>(kind) * 101;
    const int stems = 7;
    const Vec3 up{0.f, 1.f, 0.f}, root{0.10f, 0.22f, 0.06f}, tip{0.32f, 0.52f, 0.16f};
    for (int i = 0; i < stems; ++i) {
        const auto dice = [&](int k) { return hash01(id + i, k, seed); };
        const float a = 2.39996f * static_cast<float>(i) + dice(1), r = 0.5f * std::sqrt((static_cast<float>(i) + 0.3f) / static_cast<float>(stems));
        const Vec3 foot{r * dmath::cos(a), 0.f, r * dmath::sin(a)};
        const float tall = look.low + (look.high - look.low) * dice(2), size = 0.8f + 0.45f * dice(3);
        const Vec3 lean{0.16f * (dice(4) - 0.5f), 0.f, 0.16f * (dice(5) - 0.5f)}, head = foot + lean + up * tall;
        const float turn = 6.2831853f * dice(6);
        const Vec3 side{0.009f * dmath::cos(turn), 0.f, 0.009f * dmath::sin(turn)};
        const std::uint32_t s0 = vertex(md, foot - side, up, root), s1 = vertex(md, foot + side, up, root), s2 = vertex(md, head, up, tip);
        md.indices.insert(md.indices.end(), {s0, s1, s2, s1, s0, s2});
        if (fine) { // a leaf on the stem
            const Vec3 out{dmath::cos(turn), 0.5f, dmath::sin(turn)}, at = foot + (head - foot) * 0.35f;
            const std::uint32_t l0 = vertex(md, at, up, root * 1.3f), l1 = vertex(md, at + out * 0.09f + side * 2.2f, up, tip), l2 = vertex(md, at + out * 0.17f, up, tip * 1.1f), l3 = vertex(md, at + out * 0.09f - side * 2.2f, up, tip);
            md.indices.insert(md.indices.end(), {l0, l1, l2, l0, l2, l3, l0, l2, l1, l0, l3, l2});
        }
        const Vec3 tone = (dice(7) < 0.3f ? look.second : look.petal) * (0.9f + 0.15f * dice(8));
        const Vec3 axis = fuhgl::math::normalize(up + Vec3{0.8f * (dice(9) - 0.5f), 0.f, 0.8f * (dice(10) - 0.5f)});
        const int petals = fine ? look.petals : std::max(3, look.petals / 2);
        if (kind == WildflowerKind::Bellflower) {
            const int bells = fine ? 5 : 3; // nodding bells along the stem
            for (int b = 0; b < bells; ++b) {
                const float t = 1.f - 0.42f * static_cast<float>(b) / static_cast<float>(bells), w = turn + 2.4f * static_cast<float>(b);
                const Vec3 out = fuhgl::math::normalize(Vec3{dmath::cos(w), 0.55f, dmath::sin(w)});
                blossom(md, foot + (head - foot) * t + out * 0.03f, out, look.radius * size * (0.8f + 0.35f * (1.f - t)), look.inner * size, look.cup * size, fine ? 5 : 3, tone, look.middle, w);
            }
        } else {
            blossom(md, head, axis, look.radius * size, look.inner * size * (fine ? 1.f : 1.15f), look.cup * size, petals, tone, look.middle, turn);
            if (fine && kind != WildflowerKind::Buttercup) // yellow, dark or violet middle; clover: a second row
                blossom(md, head + axis * (kind == WildflowerKind::Clover ? 0.028f : 0.012f), axis, look.radius * size * (kind == WildflowerKind::Clover ? 0.7f : 0.34f), look.radius * size * (kind == WildflowerKind::Clover ? 0.5f : 0.3f), -0.012f, 4,
                        kind == WildflowerKind::Clover ? look.second : look.middle, kind == WildflowerKind::Clover ? look.second : look.middle * 1.1f, turn);
        }
    }
    return md;
}

std::vector<WildflowerLayer> scatterWildflowers(const GeneratedWorld& w, const WildflowerParams& p) {
    std::vector<WildflowerLayer> layers(static_cast<std::size_t>(WildflowerKind::Count));
    for (std::size_t k = 0; k < layers.size(); ++k) layers[k].kind = static_cast<WildflowerKind>(k);
    if (w.gridW < 2 || w.heightmap.empty() || w.splatmap.size() < w.heightmap.size() * 4 || p.maxClumps <= 0) return {};
    const float half = w.sizeX * 0.5f, patch = std::max(1.f, p.patchSize), shade = std::max(0.1f, p.shadeRadius);
    std::set<std::pair<int, int>> trunks;
    for (const auto& t : w.trees) trunks.insert({static_cast<int>(std::floor(t.position.x / shade)), static_cast<int>(std::floor(t.position.z / shade))});
    struct Spot { float x, y, z, rank; std::size_t kind; std::uint32_t id; };
    std::vector<Spot> spots;
    constexpr float cell = 0.9f;
    const int cells = static_cast<int>(w.sizeX / cell);
    const float limit = 1.f - 0.62f * std::min(1.f, std::max(0.f, p.share)) - 0.12f; // value noise gathers around 0.5
    for (int j = 1; j + 1 < cells; ++j)
        for (int i = 1; i + 1 < cells; ++i) {
            const float x = -half + (static_cast<float>(i) + hash01(i, j, p.seed)) * cell, z = -half + (static_cast<float>(j) + hash01(i, j, p.seed + 17u)) * cell;
            if (!p.focus.empty() && std::none_of(p.focus.begin(), p.focus.end(), [&](const GrassFocus& f) { return dmath::hypot(x - f.center.x, z - f.center.y) < f.radius; })) continue;
            const float field = 0.7f * noise(x / patch, z / patch, p.seed + 5u) + 0.3f * noise(x / patch * 2.7f, z / patch * 2.7f, p.seed + 9u);
            const float grown = std::min(1.f, std::max(0.f, (field - limit) / 0.14f)) * 0.75f + 0.012f; // a few stand alone
            if (hash01(i, j, p.seed + 33u) > grown) continue;
            const int gx = std::min(w.gridW - 1, static_cast<int>((x / w.sizeX + 0.5f) * static_cast<float>(w.gridW - 1) + 0.5f)), gz = std::min(w.gridW - 1, static_cast<int>((z / w.sizeZ + 0.5f) * static_cast<float>(w.gridW - 1) + 0.5f));
            if (w.splatmap[(static_cast<std::size_t>(gx) + static_cast<std::size_t>(w.gridW) * static_cast<std::size_t>(gz)) * 4] < 150) continue; // roads, yards, rock
            const float y = w.heightAt(x, z);
            if (y < w.waterLevelWorld + 0.2f || std::max(std::fabs(w.heightAt(x + 1.f, z) - y), std::fabs(w.heightAt(x, z + 1.f) - y)) > 0.7f) continue;
            if (trunks.count({static_cast<int>(std::floor(x / shade)), static_cast<int>(std::floor(z / shade))}) != 0) continue;
            // two leading kinds per patch, a stranger now and then
            const int px = static_cast<int>(std::floor(x / (patch * 1.7f) + 0.8f * noise(x / 7.f, z / 7.f, p.seed + 3u))), pz = static_cast<int>(std::floor(z / (patch * 1.7f) + 0.8f * noise(x / 7.f, z / 7.f, p.seed + 4u)));
            const float pick = hash01(i, j, p.seed + 41u), count = static_cast<float>(WildflowerKind::Count);
            const float choice = pick < 0.56f ? hash01(px, pz, p.seed + 61u) : pick < 0.88f ? hash01(px, pz, p.seed + 67u) : hash01(i, j, p.seed + 71u);
            spots.push_back({x, y, z, hash01(i, j, p.seed + 81u), std::min(layers.size() - 1, static_cast<std::size_t>(choice * count)), static_cast<std::uint32_t>(i * 7919 + j)});
        }
    const float keep = std::min(1.f, static_cast<float>(p.maxClumps) / static_cast<float>(std::max<std::size_t>(1, spots.size())));
    int left = p.maxClumps;
    for (const auto& s : spots) {
        if (s.rank > keep || left <= 0) continue;
        --left;
        const float size = 0.85f + 0.4f * hash01(static_cast<int>(s.id), 3, p.seed);
        layers[s.kind].transforms.push_back(fuhgl::math::translate({s.x, s.y - 0.02f, s.z}) * fuhgl::math::rotateY(6.2831853f * hash01(static_cast<int>(s.id), 5, p.seed)) * fuhgl::math::scale(Vec3{size, size, size}));
    }
    layers.erase(std::remove_if(layers.begin(), layers.end(), [](const WildflowerLayer& l) { return l.transforms.empty(); }), layers.end());
    return layers;
}

} // namespace fuhglgraphics::procedural
