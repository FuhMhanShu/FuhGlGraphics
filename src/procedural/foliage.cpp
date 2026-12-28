#include <fuhglgraphics/procedural/foliage.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fuhglgraphics::procedural {
using fuhgl::math::Vec3;
using fuhgl::render::MeshData;

namespace {
constexpr std::size_t stride = MeshData::kFloatsPerVertex;

float chance(unsigned seed, unsigned question) {
    std::uint32_t h = seed * 2654435761u ^ (question * 40503u + 0x9e3779b9u);
    h ^= h >> 15; h *= 0x85ebca6bu; h ^= h >> 13; h *= 0xc2b2ae35u; h ^= h >> 16;
    return float(h >> 8) / 16777216.f;
}
Vec3 aside(const Vec3& a) {
    const Vec3 other = std::fabs(a.y) < 0.9f ? Vec3{0.f, 1.f, 0.f} : Vec3{1.f, 0.f, 0.f};
    return fuhgl::math::normalize(fuhgl::math::cross(other, a));
}
Vec3 turned(const Vec3& v, const Vec3& axis, float angle) { // v is perpendicular to axis
    return v * std::cos(angle) + fuhgl::math::cross(axis, v) * std::sin(angle);
}
float fract(float x) { return x - std::floor(x); }
} // namespace

void appendLeafTufts(MeshData& out, const std::vector<LeafTuft>& tufts, LeafCardKind kind, int cards) {
    cards = std::clamp(cards, 1, 4);
    const bool needles = kind == LeafCardKind::Needles;
    const float base = needles ? -24.f : -20.f;
    out.vertices.reserve(out.vertices.size() + tufts.size() * std::size_t(cards) * 8 * stride);
    for (const auto& tuft : tufts) {
        const Vec3 axis = fuhgl::math::normalize(tuft.out);
        const Vec3 first = needles ? aside(axis) : turned(aside(axis), axis, 6.2831853f * chance(tuft.seed, 1));
        for (int k = 0; k < cards; ++k) {
            const float size = tuft.size * (0.88f + 0.24f * chance(tuft.seed, 10u + unsigned(k)));
            // Broad: the first card faces outwards and closes the crown, the others stand on edge. Needles: flat twigs.
            Vec3 up = axis, side = turned(first, axis, needles ? (k == 0 ? 0.f : k % 2 ? 0.75f : -0.75f) : 3.1415927f * float(k) / float(std::max(1, cards - 1)));
            Vec3 middle = tuft.center;
            if (!needles && k == 0 && cards > 1) {
                up = turned(first, axis, 1.5707963f);
                side = first;
                middle = middle + axis * (0.16f * size);
            }
            const float light = 0.93f + 0.14f * chance(tuft.seed, 20u + unsigned(k));
            const Vec3 half = side * (0.5f * size);
            const Vec3 root = middle - up * (0.5f * size), tip = middle + up * (0.5f * size);
            const Vec3 corner[4] = {root - half, root + half, tip + half, tip - half};
            const float u[4] = {0.f, 1.f, 1.f, 0.f}, v[4] = {0.f, 0.f, 1.f, 1.f};
            for (int back = 0; back < 2; ++back) {
                const auto start = std::uint32_t(out.vertexCount());
                for (int i = 0; i < 4; ++i)
                    out.vertices.insert(out.vertices.end(), {corner[i].x, corner[i].y, corner[i].z, tuft.normal.x, tuft.normal.y, tuft.normal.z,
                                                             tuft.color.x * light, tuft.color.y * light, tuft.color.z * light, base + u[i], v[i]});
                if (back == 0) out.indices.insert(out.indices.end(), {start, start + 1, start + 2, start, start + 2, start + 3});
                else out.indices.insert(out.indices.end(), {start, start + 2, start + 1, start, start + 3, start + 2});
            }
        }
    }
}

std::size_t leafCardCount(const MeshData& mesh) {
    std::size_t corners = 0;
    for (std::size_t v = 0; v < mesh.vertexCount(); ++v) corners += isLeafCard(mesh.vertices[v * stride + 9]);
    return corners / 8;
}

MeshData thinLeafCards(const MeshData& mesh, float share) {
    const std::size_t cards = leafCardCount(mesh);
    share = std::clamp(share, 0.02f, 1.f);
    if (cards == 0 || share >= 1.f) return mesh;
    // The cards are the last vertices and triangles, eight and four each.
    const std::size_t rest = mesh.vertexCount() - cards * 8, other = mesh.indices.size() - cards * kLeafCardTriangles * 3;
    MeshData out;
    out.vertices.assign(mesh.vertices.begin(), mesh.vertices.begin() + std::ptrdiff_t(rest * stride));
    out.indices.assign(mesh.indices.begin(), mesh.indices.begin() + std::ptrdiff_t(other));
    const float grow = std::min(std::sqrt(1.f / share), 2.4f);
    float owed = 0.5f;
    for (std::size_t c = 0; c < cards; ++c) {
        owed += share;
        if (owed < 1.f) continue;
        owed -= 1.f;
        const auto start = std::uint32_t(out.vertexCount());
        const float* from = &mesh.vertices[(rest + c * 8) * stride];
        Vec3 middle{};
        for (int i = 0; i < 4; ++i) middle = middle + Vec3{from[std::size_t(i) * stride], from[std::size_t(i) * stride + 1], from[std::size_t(i) * stride + 2]} * 0.25f;
        for (std::size_t i = 0; i < 8; ++i) {
            const float* v = from + i * stride;
            const Vec3 at = middle + (Vec3{v[0], v[1], v[2]} - middle) * grow;
            out.vertices.insert(out.vertices.end(), {at.x, at.y, at.z});
            out.vertices.insert(out.vertices.end(), v + 3, v + stride);
        }
        for (std::size_t i = 0; i < kLeafCardTriangles * 3; ++i)
            out.indices.push_back(start + mesh.indices[other + c * kLeafCardTriangles * 3 + i] - std::uint32_t(rest + c * 8));
    }
    return out;
}

bool leafCardCovers(float u, float v) {
    const bool needles = u < -21.5f;
    const float x = u + (needles ? 24.f : 20.f), y = v;
    if (needles) {
        const float t = std::clamp((y + 0.03f) / 0.10f, 0.f, 1.f);
        const float side = std::fabs(x - 0.5f), wide = 0.47f * (1.f - 0.82f * y) * t * t * (3.f - 2.f * t);
        const float twig = y * 8.f - side * 7.f;
        if (side > wide * (0.86f + 0.14f * std::sin(std::floor(twig) * 2.4f))) return false;
        if (side < 0.022f) return true;
        const float across = std::fabs(fract(twig) - 0.5f) * 2.f, comb = std::fabs(fract(side * 46.f + std::floor(twig) * 0.37f) - 0.5f) * 2.f;
        return across < 0.50f + 0.36f * comb;
    }
    const float gx = x * 7.f, gy = y * 7.f;
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
            const float idx = std::floor(gx) + float(i), idy = std::floor(gy) + float(j);
            float a = fract((idx + 3.f) * 0.1031f), b = fract((idy + 3.f) * 0.1030f), c = fract((idx + 3.f) * 0.0973f);
            const float d = a * (b + 33.33f) + b * (c + 33.33f) + c * (a + 33.33f);
            a += d, b += d, c += d;
            const float hx = fract((a + b) * c), hy = fract((a + c) * b);
            const float ax = idx + 0.5f + (hx - 0.5f) * 0.8f, ay = idy + 0.5f + (hy - 0.5f) * 0.8f;
            const float fx = ax / 7.f - 0.5f, fy = ay / 7.f - 0.5f;
            if (fx * fx + fy * fy > 0.155f) continue;
            const float turn = std::atan2(ay / 7.f - 0.1f, ax / 7.f - 0.5f) + (hy - 0.5f) * 1.8f;
            const float cx = std::cos(turn), sx = std::sin(turn), dx = gx - ax, dy = gy - ay;
            const float along = (dx * cx + dy * sx) / 0.92f, across = std::fabs(-dx * sx + dy * cx);
            if (std::fabs(along) < 1.f && across <= 0.46f * (1.f - along * along) * (1.f - 0.32f * along)) return true;
        }
    return false;
}

} // namespace fuhglgraphics::procedural
