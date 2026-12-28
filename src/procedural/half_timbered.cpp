// Crooked half-timbered houses and the plots they stand on, see half_timbered.hpp.

#include <fuhglgraphics/procedural/half_timbered.hpp>

#include <fuhglgraphics/math/deterministic.hpp>
#include <fuhglgraphics/procedural/footprint_building.hpp>

#include <algorithm>
#include <cmath>
#include <functional>

namespace fuhglgraphics::procedural {

namespace dmath = fuhglgraphics::math::dmath;
using fuhgl::math::Vec2;
using fuhgl::math::Vec3;
using fuhgl::render::MeshData;

namespace {

constexpr float kPi = 3.14159265f;

/// Small deterministic generator, independent of the world's random stream.
struct Dice {
    std::uint32_t s;
    explicit Dice(std::uint32_t seed) : s(seed * 2654435761u + 0x9E3779B9u) {}
    std::uint32_t next() {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        if (s == 0) s = 0x9E3779B9u;
        return s;
    }
    float unit() { return static_cast<float>(next() >> 8) / 16777216.f; }
    float in(float a, float b) { return a + (b - a) * unit(); }
    bool chance(float p) { return unit() < p; }
};

float dot3(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

bool insideRing(const std::vector<Vec2>& ring, float x, float y) {
    bool in = false;
    for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++)
        if ((ring[i].y > y) != (ring[j].y > y) &&
            x < (ring[j].x - ring[i].x) * (y - ring[i].y) / (ring[j].y - ring[i].y) + ring[i].x) in = !in;
    return in;
}

/// Four-sided patch, split so that the warp can bend it. a-b-c-d counter-clockwise seen from `n`.
/// UV: meters along `along` and `up` from the origin, divided by the tile size.
void patch(MeshData& md, const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Vec3& n, const Vec3& color,
           const Vec3& along, const Vec3& up, const Vec2& tile, float cell = 2.6f) {
    const auto length = [](const Vec3& v) { return dmath::sqrt(dot3(v, v)); };
    const int nu = std::clamp(static_cast<int>(std::ceil(std::max(length(b - a), length(c - d)) / cell)), 1, 24);
    const int nv = std::clamp(static_cast<int>(std::ceil(std::max(length(d - a), length(c - b)) / cell)), 1, 24);
    const auto base = static_cast<std::uint32_t>(md.vertexCount());
    for (int j = 0; j <= nv; ++j)
        for (int i = 0; i <= nu; ++i) {
            const float u = static_cast<float>(i) / nu, v = static_cast<float>(j) / nv;
            const Vec3 p = (a * (1.f - u) + b * u) * (1.f - v) + (d * (1.f - u) + c * u) * v;
            md.vertices.insert(md.vertices.end(), {p.x, p.y, p.z, n.x, n.y, n.z, color.x, color.y, color.z,
                                                   dot3(p, along) / tile.x, dot3(p, up) / tile.y});
        }
    const auto row = static_cast<std::uint32_t>(nu + 1);
    for (std::uint32_t j = 0; j < static_cast<std::uint32_t>(nv); ++j)
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(nu); ++i) {
            const std::uint32_t k = base + j * row + i;
            md.indices.insert(md.indices.end(), {k, k + 1, k + 1 + row, k, k + 1 + row, k + row});
        }
}

const Vec3 kUp{0.f, 1.f, 0.f};
const Vec2 kPlainTile{1.f, 1.f};

/// One wall plane: `o` is its lower left corner seen from outside, `d` runs to the right.
struct Side {
    Vec3 o, d, n;
    float length;
    Vec3 at(float u, float v, float out = 0.f) const { return o + d * u + kUp * v + n * out; }
};

/// Beam on a wall from (u0,v0) to (u1,v1), `width` wide, from `back` to `front` in front of the plane.
/// `ends` closes both ends; most beams run into others, and a town has a hundred thousand of them.
void beam(MeshData& md, const Side& s, float u0, float v0, float u1, float v1, float width, float front,
          const Vec3& color, float back = -0.01f, bool ends = false, bool flat = false) {
    const float du = u1 - u0, dv = v1 - v0, l = dmath::sqrt(du * du + dv * dv);
    if (l < 0.05f) return;
    const float pu = -dv / l * width * 0.5f, pv = du / l * width * 0.5f; // to the left of the direction
    const Vec3 along = s.d * (du / l) + kUp * (dv / l), left = s.d * (-dv / l) + kUp * (du / l);
    const auto corner = [&](bool end, bool leftSide, float out) {
        return s.at((end ? u1 : u0) + (leftSide ? pu : -pu), (end ? v1 : v0) + (leftSide ? pv : -pv), out);
    };
    // Texture axes lie in the face: an axis along the normal gives no texture direction, and relief turns to noise.
    const auto face = [&](const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Vec3& n, float shade) {
        const bool end = std::fabs(dot3(n, along)) > 0.5f, topOrBottom = std::fabs(dot3(n, left)) > 0.5f;
        patch(md, a, b, c, d, n, color * shade, end ? s.n : along, topOrBottom ? s.n : left, kPlainTile, 2.6f);
    };
    if (flat) {
        // u in repeats along the beam, v 0..1 across it; the start differs so that no two beams look alike
        const std::size_t first = md.vertices.size();
        face(corner(false, false, front), corner(true, false, front), corner(true, true, front), corner(false, true, front), s.n, 1.f);
        const float from = dot3(corner(false, false, front), along), low = dot3(corner(false, false, front), left);
        for (std::size_t k = first; k + 10 < md.vertices.size(); k += 11) {
            const Vec3 q{md.vertices[k], md.vertices[k + 1], md.vertices[k + 2]};
            md.vertices[k + 9] = (dot3(q, along) - from) / 1.6f + u0 * 0.37f + v0 * 0.61f;
            md.vertices[k + 10] = std::clamp((dot3(q, left) - low) / width, 0.f, 1.f);
        }
        return;
    }
    face(corner(false, false, front), corner(true, false, front), corner(true, true, front), corner(false, true, front), s.n, 1.f);
    face(corner(false, true, front), corner(true, true, front), corner(true, true, back), corner(false, true, back), left, 1.f);
    face(corner(false, false, back), corner(true, false, back), corner(true, false, front), corner(false, false, front), left * -1.f, 0.8f);
    if (!ends) return;
    face(corner(true, false, front), corner(true, false, back), corner(true, true, back), corner(true, true, front), along, 0.9f);
    face(corner(false, false, back), corner(false, false, front), corner(false, true, front), corner(false, true, back), along * -1.f, 0.9f);
}

struct Builder {
    const HalfTimberedParams& p;
    HalfTimberedMesh out;
    Dice dice;
    Vec2 plaster, masonry, covering, planks;
    Vec3 frameColor, shutterColor;
    bool shutters, flowers;

    explicit Builder(const HalfTimberedParams& params) : p(params), dice(params.seed) {
        plaster = facadeTileMeters(p.barn ? FacadeMaterial::Wood : FacadeMaterial::Plaster);
        masonry = facadeTileMeters(FacadeMaterial::Stone);
        covering = roofTileMeters(p.roofMaterial);
        planks = facadeTileMeters(FacadeMaterial::Wood);
        frameColor = {0.86f, 0.83f, 0.74f};
        static const Vec3 paint[4] = {{0.20f, 0.33f, 0.20f}, {0.42f, 0.13f, 0.09f}, {0.17f, 0.27f, 0.36f}, {0.34f, 0.21f, 0.11f}};
        shutterColor = paint[dice.next() % 4u];
        shutters = dice.chance(0.4f);
        flowers = dice.chance(0.45f);
    }
    Vec3 timber() { return p.timberColor * dice.in(0.82f, 1.2f); }
    void post(const Side& s, float u, float v0, float v1, float width = 0.2f) {
        lath(s, u + dice.in(-0.03f, 0.03f), v0, u + dice.in(-0.03f, 0.03f), v1, width * dice.in(0.9f, 1.15f), 0.06f, timber());
    }
    /// Everything that stands out by less than a hand's width may be a flat face, see flatBeams.
    void lath(const Side& s, float u0, float v0, float u1, float v1, float width, float front, const Vec3& color, float back = -0.01f, bool ends = false) {
        const bool flat = p.flatBeams && front < 0.14f;
        beam(out.details, s, u0, v0, u1, v1, width, front, color, back, ends && !flat, flat);
    }
    void rail(const Side& s, float u0, float u1, float v, float width = 0.18f, float front = 0.07f) {
        lath(s, u0, v + dice.in(-0.025f, 0.025f), u1, v + dice.in(-0.025f, 0.025f), width, front, timber());
    }
    void brace(const Side& s, float u0, float v0, float u1, float v1) {
        lath(s, u0, v0, u1, v1, 0.16f * dice.in(0.9f, 1.15f), 0.045f, timber());
    }
    /// Window centred at `u`, sill at `v`.
    void window(const Side& s, float u, float v, float w, float h, bool boxes) {
        const float l = u - w * 0.5f, r = u + w * 0.5f;
        const Vec3 wood = p.timberColor;
        patch(out.glass, s.at(l, v, 0.025f), s.at(r, v, 0.025f), s.at(r, v + h, 0.025f), s.at(l, v + h, 0.025f), s.n,
              {0.25f, 0.31f, 0.36f}, s.d, kUp, kPlainTile, 10.f);
        lath(s, l - 0.12f, v - 0.05f, r + 0.12f, v - 0.05f, 0.11f, 0.13f, wood * 1.15f, 0.f, true);
        lath(s, l - 0.1f, v + h + 0.05f, r + 0.1f, v + h + 0.05f, 0.1f, 0.09f, wood);
        lath(s, l - 0.045f, v, l - 0.045f, v + h, 0.09f, 0.08f, wood);
        lath(s, r + 0.045f, v, r + 0.045f, v + h, 0.09f, 0.08f, wood);
        const auto bar = [&](float u0, float v0, float u1, float v1) {
            patch(out.details, s.at(u0, v0, 0.05f), s.at(u1, v0, 0.05f), s.at(u1, v1, 0.05f), s.at(u0, v1, 0.05f), s.n, frameColor, s.d, kUp, kPlainTile, 10.f);
            if (p.flatBeams)
                for (std::size_t k = out.details.vertices.size() - 44; k < out.details.vertices.size(); k += 11) out.details.vertices[k + 10] = 0.5f; // not on the edge of a beam
        };
        bar(u - 0.028f, v, u + 0.028f, v + h);
        bar(l, v + h * 0.55f - 0.025f, r, v + h * 0.55f + 0.025f);
        ++out.windowCount;
        if (!boxes) return;
        if (shutters)
            for (int k = -1; k <= 1; k += 2)
                lath(s, u + k * (w * 0.5f + 0.1f + w * 0.24f), v - 0.02f, u + k * (w * 0.5f + 0.1f + w * 0.24f), v + h + 0.02f,
                     w * 0.44f, 0.1f, shutterColor * dice.in(0.9f, 1.1f), 0.05f, true);
        if (flowers && dice.chance(0.7f)) {
            lath(s, l, v - 0.17f, r, v - 0.17f, 0.17f, 0.3f, wood * 1.3f, 0.08f, !p.flatBeams);
            for (int k = 0; k < 4; ++k) {
                const float at = l + w * (k + 0.5f) / 4.f;
                const Vec3 color = k % 2 == 0 ? Vec3{0.75f, 0.09f, 0.08f} : Vec3{0.17f, 0.38f, 0.10f};
                lath(s, at - 0.08f, v - 0.03f, at + 0.08f, v - 0.03f, 0.17f, dice.in(0.27f, 0.36f), color, 0.1f, !p.flatBeams);
            }
        }
    }
    void door(const Side& s, float u, float v) {
        const float w = 1.05f, h = 2.05f;
        const Vec3 wood = Vec3{0.33f, 0.19f, 0.10f} * dice.in(0.85f, 1.15f);
        for (int k = 0; k < 4; ++k) { // boards
            const float at = u - w * 0.5f + w * (k + 0.5f) / 4.f;
            lath(s, at, v - 0.05f, at, v + h, w / 4.f - 0.02f, 0.04f, wood * dice.in(0.85f, 1.15f), 0.f);
        }
        for (float at : {0.4f, 1.6f}) lath(s, u - w * 0.45f, v + at, u + w * 0.45f, v + at, 0.08f, 0.06f, {0.10f, 0.10f, 0.11f}, 0.03f);
        for (int k = -1; k <= 1; k += 2) lath(s, u + k * (w * 0.5f + 0.08f), v - 0.1f, u + k * (w * 0.5f + 0.08f), v + h, 0.17f, 0.1f, p.timberColor);
        lath(s, u - w * 0.5f - 0.2f, v + h + 0.09f, u + w * 0.5f + 0.2f, v + h + 0.09f, 0.19f, 0.13f, p.timberColor, 0.f, true);
        lath(s, u - w * 0.7f, v - 0.12f, u + w * 0.7f, v - 0.12f, 0.2f, 0.45f, {0.48f, 0.46f, 0.43f}, 0.f, true); // step
    }
};

} // namespace

bool MedievalPlot::contains(const Vec2& q, float margin) const {
    const Vec2 r = q - center;
    return std::fabs(r.x * axis.x + r.y * axis.y) <= width * 0.5f + margin &&
           std::fabs(-r.x * axis.y + r.y * axis.x) <= depth * 0.5f + margin;
}

std::vector<MedievalPlot> medievalPlots(const std::vector<Vec2>& outline, std::uint32_t seed) {
    std::vector<MedievalPlot> plots;
    const std::vector<Vec2> ring = cleanFootprint(outline);
    if (ring.size() < 3) return plots;
    // frame: the edge direction with the smallest bounding box
    Vec2 axis{1.f, 0.f};
    float x0 = 0.f, x1 = 0.f, y0 = 0.f, y1 = 0.f, best = 1e30f;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2 e = ring[(i + 1) % ring.size()] - ring[i];
        const float l = dmath::hypot(e.x, e.y);
        if (l < 1e-3f) continue;
        const Vec2 a{e.x / l, e.y / l};
        float ax0 = 1e30f, ax1 = -1e30f, ay0 = 1e30f, ay1 = -1e30f;
        for (const Vec2& q : ring) {
            const float u = q.x * a.x + q.y * a.y, v = -q.x * a.y + q.y * a.x;
            ax0 = std::min(ax0, u); ax1 = std::max(ax1, u); ay0 = std::min(ay0, v); ay1 = std::max(ay1, v);
        }
        const float area = (ax1 - ax0) * (ay1 - ay0);
        if (area < best - 1e-3f) { best = area; axis = a; x0 = ax0; x1 = ax1; y0 = ay0; y1 = ay1; }
    }
    // grid of about 1 m cells, then the largest free rectangle again and again
    const int nx = std::clamp(static_cast<int>(std::ceil(x1 - x0)), 1, 256), ny = std::clamp(static_cast<int>(std::ceil(y1 - y0)), 1, 256);
    const float cx = (x1 - x0) / nx, cy = (y1 - y0) / ny;
    std::vector<char> free(static_cast<std::size_t>(nx) * ny, 0);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const float u = x0 + (i + 0.5f) * cx, v = y0 + (j + 0.5f) * cy;
            free[static_cast<std::size_t>(i) + static_cast<std::size_t>(nx) * j] =
                insideRing(ring, u * axis.x - v * axis.y, u * axis.y + v * axis.x) ? 1 : 0;
        }
    Dice dice(seed);
    const auto house = [&](float u, float v, float w, float d, bool gableAlongU) {
        MedievalPlot plot;
        plot.center = {u * axis.x - v * axis.y, u * axis.y + v * axis.x};
        plot.axis = gableAlongU ? axis : Vec2{-axis.y, axis.x};
        plot.width = gableAlongU ? w : d;
        plot.depth = gableAlongU ? d : w;
        plots.push_back(plot);
    };
    for (int wing = 0; wing < 12; ++wing) {
        std::vector<int> height(static_cast<std::size_t>(nx), 0);
        float bestArea = 0.f;
        int bi = 0, bj = 0, bw = 0, bh = 0;
        for (int j = 0; j < ny; ++j) {
            for (int i = 0; i < nx; ++i) height[static_cast<std::size_t>(i)] = free[static_cast<std::size_t>(i) + static_cast<std::size_t>(nx) * j] ? height[static_cast<std::size_t>(i)] + 1 : 0;
            for (int i = 0; i < nx; ++i) {
                int h = 1 << 20;
                for (int k = i; k < nx && height[static_cast<std::size_t>(k)] > 0; ++k) {
                    h = std::min(h, height[static_cast<std::size_t>(k)]);
                    const float w = (k - i + 1) * cx, d = h * cy, area = w * d;
                    if (std::min(w, d) >= 3.2f && area > bestArea + 1e-3f) { bestArea = area; bi = i; bj = j - h + 1; bw = k - i + 1; bh = h; }
                }
            }
        }
        if (bestArea < 14.f) break;
        for (int j = bj; j < bj + bh; ++j)
            for (int i = bi; i < bi + bw; ++i) free[static_cast<std::size_t>(i) + static_cast<std::size_t>(nx) * j] = 0;
        // rows of houses along the longer side
        const float w = bw * cx, d = bh * cy, u0 = x0 + bi * cx, v0 = y0 + bj * cy;
        const bool alongU = w >= d;
        const float length = alongU ? w : d, across = alongU ? d : w;
        const int rows = across > 17.f ? 2 : 1;
        const float rowDepth = rows == 1 ? across : std::min(across * 0.5f, 12.f);
        // 6 to 11.5 m wide: a wider house gets a roof as high as a church
        const int count = std::max(1, static_cast<int>(length / 7.6f + 0.42f));
        for (int row = 0; row < rows; ++row) {
            std::vector<float> share(static_cast<std::size_t>(count));
            float sum = 0.f;
            for (float& s : share) { s = dice.in(0.85f, 1.15f); sum += s; }
            float from = 0.f;
            for (float s : share) {
                const float along = length * s / sum;
                const float mid = from + along * 0.5f, depth = row == 0 ? rowDepth * 0.5f : across - rowDepth * 0.5f;
                from += along;
                // the ridge follows the longer side; in a row most gables look at the street
                bool ridgeAcross = along <= rowDepth;
                if (count > 1 && rowDepth <= 11.f && dice.chance(0.25f)) ridgeAcross = false;
                if (alongU) house(u0 + mid, v0 + depth, along, rowDepth, ridgeAcross);
                else house(u0 + depth, v0 + mid, rowDepth, along, !ridgeAcross);
            }
        }
    }
    return plots;
}

HalfTimberedMesh buildHalfTimberedHouse(const HalfTimberedParams& p) {
    Builder b(p);
    HalfTimberedMesh& out = b.out;
    Dice& dice = b.dice;
    const int floors = std::max(1, p.floors);
    const float fh = std::max(2.2f, p.floorHeight);
    const float g0 = p.groundMax + (p.barn ? 0.1f : 0.35f), base = std::min(p.groundMin, p.groundMax) - 0.5f;
    const float eave = g0 + floors * fh;
    // outline of a storey: x-, x+, z-, z+
    struct Outline { float xn, xp, zn, zp; };
    const auto outline = [&](int storey, float extra = 0.f) {
        const float j = p.barn ? 0.f : p.jetty * storey;
        const auto edge = [&](float half, int side) { return half + (p.party[side] ? 0.06f : j + extra); };
        return Outline{-edge(p.width * 0.5f, 1), edge(p.width * 0.5f, 0), -edge(p.depth * 0.5f, 3), edge(p.depth * 0.5f, 2)};
    };
    const auto sideOf = [](const Outline& o, int side) {
        switch (side) {
            case 0: return Side{{o.xp, 0.f, o.zp}, {0.f, 0.f, -1.f}, {1.f, 0.f, 0.f}, o.zp - o.zn};
            case 1: return Side{{o.xn, 0.f, o.zn}, {0.f, 0.f, 1.f}, {-1.f, 0.f, 0.f}, o.zp - o.zn};
            case 2: return Side{{o.xn, 0.f, o.zp}, {1.f, 0.f, 0.f}, {0.f, 0.f, 1.f}, o.xp - o.xn};
            default: return Side{{o.xp, 0.f, o.zn}, {-1.f, 0.f, 0.f}, {0.f, 0.f, -1.f}, o.xp - o.xn};
        }
    };
    const Vec3 stoneTint{0.92f, 0.89f, 0.83f};

    // --- plinth ---
    for (int side = 0; side < 4; ++side) {
        const Side s = sideOf(outline(0, 0.09f), side);
        patch(out.stone, s.at(0.f, base), s.at(s.length, base), s.at(s.length, g0), s.at(0.f, g0), s.n, stoneTint, s.d, kUp, b.masonry);
        if (!p.party[side])
            patch(out.stone, s.at(0.f, g0), s.at(s.length, g0), s.at(s.length, g0, -0.12f), s.at(0.f, g0, -0.12f), kUp, stoneTint, s.d, s.n, b.masonry);
    }

    // --- storeys ---
    for (int f = 0; f < floors; ++f) {
        const float y0 = g0 + f * fh, y1 = y0 + fh;
        const bool stone = !p.barn && (f < p.stoneFloors || (f == 0 && p.stoneGround));
        const bool boards = !p.barn && !stone && f >= p.boardsFrom;
        for (int side = 0; side < 4; ++side) {
            const Side s = sideOf(outline(f), side);
            const float L = s.length;
            patch(stone ? out.stone : boards ? out.boards : out.walls, s.at(0.f, y0), s.at(L, y0), s.at(L, y1), s.at(0.f, y1), s.n,
                  stone ? stoneTint : boards ? p.boardTint : p.wallTint, s.d, kUp, stone ? b.masonry : boards ? b.planks : b.plaster);
            if (p.party[side]) continue;
            if (f > 0 && p.jetty > 0.02f && !p.barn) {
                // underside of the jetty with the ends of the floor joists
                patch(out.details, s.at(0.f, y0 - 0.02f, -p.jetty - 0.02f), s.at(L, y0 - 0.02f, -p.jetty - 0.02f), s.at(L, y0 - 0.02f), s.at(0.f, y0 - 0.02f),
                      {0.f, -1.f, 0.f}, p.timberColor * 0.7f, s.d, s.n, kPlainTile);
                const int joists = std::max(2, static_cast<int>(L / 1.3f));
                for (int k = 0; k <= joists; ++k) {
                    const float u = 0.12f + (L - 0.24f) * k / joists;
                    b.lath(s, u, y0 - 0.24f, u, y0 - 0.02f, 0.17f, 0.05f, b.timber(), -p.jetty - 0.05f, true);
                }
            }
            const int bays = std::max(1, static_cast<int>(L / 1.75f + 0.4f));
            const float bay = L / bays;
            const int doorBay = f == 0 && side == p.doorSide ? bays / 2 : -1;
            if (p.barn) {
                for (int k = 0; k <= bays; ++k) b.post(s, std::clamp(bay * k, 0.1f, L - 0.1f), y0, y1, 0.17f);
                b.rail(s, 0.f, L, y1 - 0.1f);
                if (doorBay >= 0) b.door(s, bay * (doorBay + 0.5f), y0);
                continue;
            }
            if (boards) { // the cladding hides the frame but for the corners
                for (float u : {0.11f, L - 0.11f}) b.post(s, u, y0 + 0.1f, y1 - 0.1f, 0.22f);
                b.rail(s, 0.f, L, y0 + 0.08f, 0.16f, 0.07f);
            } else if (!stone) {
                for (int k = 0; k <= bays; ++k) b.post(s, std::clamp(bay * k, 0.11f, L - 0.11f), y0 + 0.1f, y1 - 0.1f, k == 0 || k == bays ? 0.25f : 0.18f);
                b.rail(s, 0.f, L, y0 + 0.11f, 0.24f, 0.09f);
            }
            b.rail(s, 0.f, L, y1 - 0.1f, 0.22f, 0.09f);
            const float sill = y0 + fh * 0.34f, w = std::min(0.95f, bay * 0.56f), h = fh * 0.42f;
            for (int k = 0; k < bays; ++k) {
                const float l = bay * k + 0.09f, r = bay * (k + 1) - 0.09f, mid = bay * (k + 0.5f);
                if (k == doorBay) { b.door(s, mid, y0 + 0.02f); continue; }
                const bool corner = bays >= 3 && (k == 0 || k == bays - 1);
                if (!corner && dice.chance(0.85f)) {
                    if (!stone && !boards) {
                        b.rail(s, l, r, sill - 0.14f, 0.13f, 0.05f);
                        if (dice.chance(0.45f)) { // St. Andrew's cross under the window
                            b.brace(s, l, y0 + 0.22f, r, sill - 0.2f);
                            b.brace(s, r, y0 + 0.22f, l, sill - 0.2f);
                        }
                    }
                    b.window(s, mid, sill, w, h, bay > 1.6f);
                    continue;
                }
                if (stone || boards) continue;
                const float top = y1 - 0.2f, bottom = y0 + 0.2f;
                if (corner) { // long foot brace leaning against the corner post
                    const bool first = k == 0;
                    b.brace(s, first ? r : l, bottom, first ? l : r, top - fh * 0.12f);
                    b.rail(s, l, r, y0 + fh * 0.5f, 0.14f, 0.05f);
                } else {
                    b.brace(s, l, bottom, r, top);
                    b.brace(s, r, bottom, l, top);
                }
            }
        }
    }

    // --- roof ---
    const Outline o = outline(floors - 1);
    const float half = (o.xp - o.xn) * 0.5f, xm = (o.xp + o.xn) * 0.5f;
    const float tanP = std::min(dmath::tan(std::clamp(p.roofPitchDeg, 25.f, 62.f) * kPi / 180.f), 8.f / half);
    const float rise = half * tanP, ridge = eave + rise;
    const float cosP = 1.f / dmath::sqrt(1.f + tanP * tanP), sinP = tanP * cosP;
    out.eaveHeight = eave;
    out.ridgeHeight = ridge;
    const float thick = p.roofMaterial == RoofMaterial::Thatch ? 0.42f : 0.16f;
    const float hip = p.barn ? 0.f : std::clamp(p.halfHip, 0.f, 0.6f);
    const float cut = ridge - rise * hip;                // where the small sloping roof begins
    const float cutBack = hip * half * 0.8f;             // how far it leans back up to the ridge
    const float zp = o.zp + (p.party[2] ? 0.02f : 0.45f), zn = o.zn - (p.party[3] ? 0.02f : 0.45f);
    for (int side = 0; side < 2; ++side) {
        const float sign = side == 0 ? 1.f : -1.f, over = p.party[side] ? 0.05f : 0.5f;
        const float xe = xm + sign * (half + over), ye = eave - over * tanP;
        const Vec3 n{sign * sinP, cosP, 0.f}, slope{-sign * cosP, sinP, 0.f}, lift = n * thick, along{0.f, 0.f, -sign}, crest = kUp * (thick / cosP); // both slopes meet above the ridge
        const Vec3 low0{xe, ye, sign > 0.f ? zp : zn}, low1{xe, ye, sign > 0.f ? zn : zp};
        const Vec3 high0{xm, ridge, low0.z}, high1{xm, ridge, low1.z};
        if (hip > 0.f) {
            // up to the cut the full length, above it the ridge ends earlier on the free gables
            const float xc = xm + sign * half * hip;
            const auto pull = [&](float z) { return z == zp ? (p.party[2] ? z : z - cutBack) : (p.party[3] ? z : z + cutBack); };
            const Vec3 mid0{xc, cut, low0.z}, mid1{xc, cut, low1.z}, top0{xm, ridge, pull(low0.z)}, top1{xm, ridge, pull(low1.z)};
            patch(out.roof, low0 + lift, low1 + lift, mid1 + lift, mid0 + lift, n, p.roofTint, along, slope, b.covering);
            patch(out.roof, mid0 + lift, mid1 + lift, top1 + crest, top0 + crest, n, p.roofTint, along, slope, b.covering);
            patch(out.details, low1, low0, mid0, mid1, n * -1.f, p.timberColor * 0.8f, along, slope, kPlainTile);
        } else {
            patch(out.roof, low0 + lift, low1 + lift, high1 + crest, high0 + crest, n, p.roofTint, along, slope, b.covering);
            patch(out.details, low1, low0, high0, high1, n * -1.f, p.timberColor * 0.8f, along, slope, kPlainTile);
        }
        // edge of the roof at the eaves, barge boards along the gables
        const Vec3 edge = p.roofMaterial == RoofMaterial::Thatch ? Vec3{0.50f, 0.40f, 0.22f} : p.timberColor * 1.1f;
        patch(out.details, low0, low1, low1 + lift, low0 + lift, {sign, 0.f, 0.f}, edge, along, kUp, kPlainTile);
        for (int end = 0; end < 2; ++end) {
            const Vec3 out3{0.f, 0.f, end == 0 ? 1.f : -1.f}, drop = n * -0.12f;
            const Vec3& low = (sign > 0.f) == (end == 0) ? low0 : low1;
            const Vec3& peak = (sign > 0.f) == (end == 0) ? high0 : high1;
            const Vec3 high = hip > 0.f && !p.party[2 + end] ? Vec3{xm + sign * half * hip, cut, peak.z} : peak;
            if (sign * out3.z > 0.f) patch(out.details, low + drop, low + lift, high + lift, high + drop, out3, edge, slope, n, kPlainTile);
            else patch(out.details, low + lift, low + drop, high + drop, high + lift, out3, edge, slope, n, kPlainTile);
        }
    }
    { // ridge tiles
        const float front = zp - (hip > 0.f && !p.party[2] ? cutBack : 0.f), rear = zn + (hip > 0.f && !p.party[3] ? cutBack : 0.f);
        const Side top{{xm, 0.f, front + 0.03f}, {0.f, 0.f, -1.f}, {1.f, 0.f, 0.f}, front - rear + 0.06f};
        const Vec3 color = p.roofMaterial == RoofMaterial::ClayTiles ? Vec3{0.50f, 0.17f, 0.10f} : p.roofMaterial == RoofMaterial::Thatch ? Vec3{0.42f, 0.33f, 0.18f} : Vec3{0.24f, 0.19f, 0.15f};
        const float y = ridge + thick / cosP, wide = p.roofMaterial == RoofMaterial::Thatch ? 0.3f : 0.17f;
        beam(out.details, top, 0.f, y, top.length, y, 0.2f, wide, color, -wide, true);
    }
    // gables
    for (int side = 2; side < 4; ++side) {
        const Side s = sideOf(o, side);
        const float L = s.length, m = L * 0.5f;
        const bool boards = !p.barn && floors >= p.boardsFrom;
        const float top = p.party[side] ? 0.f : m * hip; // half width of the cut gable
        patch(boards ? out.boards : out.walls, s.at(0.f, eave), s.at(L, eave), s.at(m + top, ridge - rise * top / m), s.at(m - top, ridge - rise * top / m), s.n,
              boards ? p.boardTint : p.wallTint, s.d, kUp, boards ? b.planks : b.plaster);
        if (p.party[side]) continue;
        if (hip > 0.f) { // the small roof over the cut gable, with its edge
            const float over = 0.45f, lie = rise * hip / cutBack, w = half * hip, foot = cut;
            const Vec3 n = fuhgl::math::normalize(s.n * lie + kUp), up = fuhgl::math::normalize(s.n * -1.f + kUp * lie), lift = n * thick;
            const Vec3 a = s.at(m - w, foot, over), c = s.at(m + w, foot, over), peak = s.at(m, ridge, over - cutBack);
            const Vec3 sideLift = kUp * (thick / cosP), edge = p.roofMaterial == RoofMaterial::Thatch ? Vec3{0.50f, 0.40f, 0.22f} : p.timberColor * 1.1f;
            patch(out.roof, a + lift, c + lift, peak + sideLift, peak + sideLift, n, p.roofTint, s.d, up, b.covering);
            patch(out.details, a, c, c + lift, a + lift, s.n, edge, s.d, kUp, kPlainTile);
            patch(out.details, c, a, s.at(m - w, foot, -0.05f), s.at(m + w, foot, -0.05f), kUp * -1.f, p.timberColor * 0.8f, s.d, s.n, kPlainTile);
        }
        const auto reach = [&](float h) { return std::max(0.f, m * (1.f - h / rise) - 0.12f); }; // half width at a height
        b.rail(s, 0.05f, L - 0.05f, eave + 0.1f, 0.24f, 0.1f);
        const float collar = std::min(rise * std::min(0.5f, 1.f - hip), 2.5f);
        b.rail(s, m - reach(collar), m + reach(collar), eave + collar, 0.17f);
        if (rise * (1.f - hip) - collar > 0.5f && !boards) b.post(s, m, eave + collar, eave + rise * (1.f - hip) - 0.35f, 0.17f);
        if (p.barn) continue;
        const bool attic = rise > 3.f;
        if (attic) {
            const float w = 0.8f, h = std::min(1.05f, collar - 0.95f);
            b.window(s, m, eave + 0.72f, w, std::max(0.5f, h), true);
            for (int k = -1; k <= 1 && !boards; k += 2) b.post(s, m + k * 0.72f, eave + 0.2f, eave + collar, 0.16f);
        } else if (!boards) b.post(s, m, eave + 0.2f, eave + collar, 0.16f);
        for (int k = -1; k <= 1 && !boards; k += 2) {
            const float outer = reach(0.35f), start = attic ? 0.8f : 0.1f;
            if (outer - start > 0.9f) {
                b.brace(s, m + k * (outer - 0.1f), eave + 0.22f, m + k * (start + 0.05f), eave + collar - 0.1f);
                const float at = start + (outer - start) * 0.5f;
                const float topAt = std::min(collar - 0.1f, rise * (1.f - (at + 0.2f) / m));
                if (topAt > 0.6f) b.post(s, m + k * at, eave + 0.2f, eave + topAt, 0.15f);
            }
            if (hip <= 0.f && rise - collar > 1.4f) b.brace(s, m + k * (reach(collar) - 0.15f), eave + collar + 0.1f, m + k * 0.08f, eave + collar + (rise - collar) * 0.55f);
        }
    }
    // dormers on the free slopes
    const float ridgeLength = o.zp - o.zn;
    if (!p.barn && ridgeLength > 6.5f && half > 2.6f)
        for (int side = 0; side < 2; ++side) {
            if (p.party[side] || !dice.chance(0.6f)) continue;
            const float sign = side == 0 ? 1.f : -1.f;
            const int count = ridgeLength > 10.f ? 2 : 1;
            for (int k = 0; k < count; ++k) {
                const float zc = o.zn + ridgeLength * (k + 1.f) / (count + 1.f) + dice.in(-0.3f, 0.3f);
                const float w = 1.5f, wall = 1.35f, peak = 0.95f;
                const float xf = half * 0.74f, y = eave + (half - xf) * tanP + thick; // front plane, foot on the tiles
                const Side s{{xm + sign * xf, 0.f, zc + sign * w * 0.5f}, {0.f, 0.f, -sign}, {sign, 0.f, 0.f}, w};
                const float back = std::min(wall / tanP + 0.1f, xf), backPeak = std::min((wall + peak) / tanP + 0.1f, xf);
                patch(out.walls, s.at(0.f, y - 0.2f), s.at(w, y - 0.2f), s.at(w, y + wall), s.at(0.f, y + wall), s.n, p.wallTint, s.d, kUp, b.plaster);
                patch(out.walls, s.at(0.f, y + wall), s.at(w, y + wall), s.at(w * 0.5f, y + wall + peak), s.at(w * 0.5f, y + wall + peak), s.n, p.wallTint, s.d, kUp, b.plaster);
                patch(out.walls, s.at(0.f, y - 0.2f, -0.05f), s.at(0.f, y - 0.2f), s.at(0.f, y + wall), s.at(0.f, y + wall, -back), s.d * -1.f, p.wallTint, s.n, kUp, b.plaster);
                patch(out.walls, s.at(w, y - 0.2f), s.at(w, y - 0.2f, -0.05f), s.at(w, y + wall, -back), s.at(w, y + wall), s.d, p.wallTint, s.n, kUp, b.plaster);
                b.window(s, w * 0.5f, y + 0.25f, 0.72f, 0.85f, false);
                for (float u : {0.08f, w - 0.08f}) b.post(s, u, y - 0.1f, y + wall, 0.15f);
                b.rail(s, 0.f, w, y + wall, 0.16f);
                const float tanD = peak / (w * 0.5f), cosD = 1.f / dmath::sqrt(1.f + tanD * tanD), sinD = tanD * cosD, eaves = 0.2f;
                for (int half2 = 0; half2 < 2; ++half2) {
                    const float dir = half2 == 0 ? -1.f : 1.f, foot = half2 == 0 ? -eaves : w + eaves;
                    const Vec3 n = s.d * (dir * sinD) + kUp * cosD, up = s.d * (-dir * cosD) + kUp * sinD;
                    const Vec3 a = s.at(foot, y + wall - eaves * tanD + 0.05f, 0.3f), c = s.at(w * 0.5f, y + wall + peak + 0.05f, -backPeak);
                    const Vec3 a2 = s.at(foot, y + wall - eaves * tanD + 0.05f, -back), c2 = s.at(w * 0.5f, y + wall + peak + 0.05f, 0.3f);
                    if (half2 == 0) patch(out.roof, a2, a, c2, c, n, p.roofTint, s.n, up, b.covering);
                    else patch(out.roof, a, a2, c, c2, n, p.roofTint, s.n, up, b.covering);
                    const float to = w * 0.5f; // board along the front edge
                    b.lath(s, foot, y + wall - eaves * tanD, to, y + wall + peak, 0.13f, 0.33f, p.timberColor, 0.2f);
                }
            }
        }
    // chimney
    if (!p.barn) {
        const float x = xm + (dice.chance(0.5f) ? 1.f : -1.f) * std::min(0.9f, half * 0.35f), z = o.zn + ridgeLength * dice.in(0.25f, 0.75f);
        const float r = 0.36f, y0 = ridge - half * 0.6f * tanP * 0.6f - 0.4f, y1 = ridge + dice.in(0.7f, 1.2f);
        const Outline c{x - r, x + r, z - r, z + r}, lid{x - r - 0.1f, x + r + 0.1f, z - r - 0.1f, z + r + 0.1f};
        for (int side = 0; side < 4; ++side) {
            const Side s = sideOf(c, side), t = sideOf(lid, side);
            patch(out.stone, s.at(0.f, y0), s.at(s.length, y0), s.at(s.length, y1), s.at(0.f, y1), s.n, stoneTint * 0.95f, s.d, kUp, b.masonry);
            patch(out.details, t.at(0.f, y1), t.at(t.length, y1), t.at(t.length, y1 + 0.16f), t.at(0.f, y1 + 0.16f), t.n, {0.50f, 0.47f, 0.43f}, t.d, kUp, kPlainTile);
        }
        const Side t = sideOf(lid, 2);
        patch(out.details, t.at(0.f, y1 + 0.16f), t.at(t.length, y1 + 0.16f), t.at(t.length, y1 + 0.16f, -t.length), t.at(0.f, y1 + 0.16f, -t.length), kUp, {0.12f, 0.11f, 0.10f}, t.d, t.n, kPlainTile);
    }

    // --- crookedness: one smooth field for all parts ---
    const float k = std::clamp(p.crooked, 0.f, 2.f);
    if (k > 0.f) {
        const bool row = p.party[0] || p.party[1] || p.party[2] || p.party[3];
        const float lean = 0.03f * k * (row ? 0.45f : 1.f), bow = 0.1f * k * (row ? 0.7f : 1.f);
        const float lx = dice.in(-lean, lean), lz = dice.in(-lean, lean), sag = dice.in(0.012f, 0.03f) * k * ridgeLength;
        float phase[6];
        for (float& a : phase) a = dice.in(0.f, 2.f * kPi);
        const float upper = p.jetty * floors + 0.6f;
        for (MeshData* md : {&out.walls, &out.boards, &out.stone, &out.roof, &out.details, &out.glass})
            for (std::size_t v = 0; v + 10 < md->vertices.size(); v += 11) {
                float *q = &md->vertices[v];
                const float x = q[0], y = q[1], z = q[2], h = std::max(0.f, y - g0), grow = std::min(1.f, h / 2.5f);
                q[0] += lx * h + bow * grow * dmath::sin(z * 0.75f + y * 0.55f + phase[0]);
                q[2] += lz * h + bow * grow * dmath::sin(x * 0.8f + y * 0.6f + phase[1]);
                float drop = 0.07f * k * grow * (dmath::sin(x * 0.7f + phase[2]) + dmath::sin(z * 0.6f + phase[3]));
                if (y > eave) {
                    const float t = std::clamp((z - o.zn + upper) / (ridgeLength + 2.f * upper), 0.f, 1.f);
                    drop -= sag * std::min(1.f, (y - eave) / std::max(1.f, rise)) * dmath::sin(t * kPi);
                }
                q[1] += drop;
            }
    }
    return std::move(b.out);
}

} // namespace fuhglgraphics::procedural
