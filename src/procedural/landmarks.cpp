#include "fuhglgraphics/procedural/landmarks.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fuhglgraphics::procedural {

namespace {

using fuhgl::math::Vec3;
using fuhgl::render::MeshData;

void vtx(MeshData& md, const Vec3& p, const Vec3& n, const Vec3& c) {
    const float v[11] = {p.x, p.y, p.z, n.x, n.y, n.z, c.x, c.y, c.z, p.x * 0.5f + p.z * 0.5f, p.y * 0.5f};
    md.vertices.insert(md.vertices.end(), v, v + 11);
}

void tri(MeshData& md, const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& col) {
    const Vec3 n = fuhgl::math::normalize(fuhgl::math::cross(b - a, c - a));
    const std::uint32_t base = static_cast<std::uint32_t>(md.vertexCount());
    vtx(md, a, n, col);
    vtx(md, b, n, col);
    vtx(md, c, n, col);
    md.indices.insert(md.indices.end(), {base, base + 1, base + 2});
}

void quad(MeshData& md, const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Vec3& col) {
    tri(md, a, b, c, col);
    tri(md, a, c, d, col);
}

/// axis-aligned box from its centre + half extents
void box(MeshData& md, const Vec3& half, const Vec3& centre, const Vec3& col) {
    MeshData b = fuhgl::render::shapes::boxData(half, col);
    const std::uint32_t base = static_cast<std::uint32_t>(md.vertexCount());
    for (std::size_t i = 0; i < b.vertexCount(); ++i) {
        b.vertices[i * 11 + 0] += centre.x;
        b.vertices[i * 11 + 1] += centre.y;
        b.vertices[i * 11 + 2] += centre.z;
    }
    md.vertices.insert(md.vertices.end(), b.vertices.begin(), b.vertices.end());
    for (std::uint32_t i : b.indices) md.indices.push_back(base + i);
}

/// gable prism: base rectangle [x0,x1] x [z0,z1] at y0, ridge (height h) along z (alongZ) or x
void gable(MeshData& md, float x0, float x1, float z0, float z1, float y0, float h, bool alongZ, const Vec3& col) {
    if (alongZ) {
        const float xm = 0.5f * (x0 + x1);
        const Vec3 a{x0, y0, z1}, b{x1, y0, z1}, c{x1, y0, z0}, d{x0, y0, z0};
        const Vec3 rf{xm, y0 + h, z1}, rb{xm, y0 + h, z0};
        quad(md, b, c, rb, rf, col); // +x slope
        quad(md, d, a, rf, rb, col); // -x slope
        tri(md, a, b, rf, col);      // front gable
        tri(md, c, d, rb, col);      // back gable
    } else {
        const float zm = 0.5f * (z0 + z1);
        const Vec3 a{x0, y0, z0}, b{x0, y0, z1}, c{x1, y0, z1}, d{x1, y0, z0};
        const Vec3 rl{x0, y0 + h, zm}, rr{x1, y0 + h, zm};
        quad(md, b, c, rr, rl, col);
        quad(md, d, a, rl, rr, col);
        tri(md, a, b, rl, col);
        tri(md, c, d, rr, col);
    }
}

/// square pyramid (spire) on [cx +- r] x [cz +- r] at y0 up to y0 + h
void pyramid(MeshData& md, float cx, float cz, float r, float y0, float h, const Vec3& col) {
    const Vec3 p0{cx - r, y0, cz - r}, p1{cx + r, y0, cz - r}, p2{cx + r, y0, cz + r}, p3{cx - r, y0, cz + r};
    const Vec3 apex{cx, y0 + h, cz};
    tri(md, p3, p2, apex, col);
    tri(md, p2, p1, apex, col);
    tri(md, p1, p0, apex, col);
    tri(md, p0, p3, apex, col);
}

float hash01(unsigned seed, unsigned k) {
    std::uint32_t h = seed * 0x9E3779B1u ^ k * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return static_cast<float>(h & 0xffffu) / 65535.f;
}

} // namespace

void appendCylinder(MeshData& md, float x, float z, float y0, float y1, float r, int sides, const Vec3& color) {
    sides = std::max(3, sides);
    const std::uint32_t base = static_cast<std::uint32_t>(md.vertexCount());
    for (int i = 0; i <= sides; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(sides);
        const Vec3 n{std::cos(a), 0.f, std::sin(a)};
        vtx(md, {x + n.x * r, y0, z + n.z * r}, n, color);
        vtx(md, {x + n.x * r, y1, z + n.z * r}, n, color);
    }
    for (int i = 0; i < sides; ++i) {
        const std::uint32_t a = base + static_cast<std::uint32_t>(2 * i);
        md.indices.insert(md.indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
    }
}

LandmarkMesh makeChurch(float lotSize, unsigned seed) {
    LandmarkMesh lm;
    const float s = std::max(6.f, lotSize);
    const Vec3 stone = Vec3{0.62f, 0.58f, 0.52f} * (0.94f + 0.1f * hash01(seed, 1));
    const Vec3 slate{0.24f, 0.25f, 0.29f}, wood{0.30f, 0.20f, 0.12f}, glass{0.20f, 0.26f, 0.42f};
    // nave along z (portal at +z), choir apse behind (-z), bell tower in front of the portal
    const float nw = s * 0.36f, nl = s * 0.62f, nh = s * 0.38f;
    const float nz = -s * 0.06f;
    box(lm.walls, {nw * 0.5f, nh * 0.5f, nl * 0.5f}, {0.f, nh * 0.5f, nz}, stone);
    gable(lm.roof, -nw * 0.5f - 0.3f, nw * 0.5f + 0.3f, nz - nl * 0.5f - 0.2f, nz + nl * 0.5f + 0.2f, nh, nw * 0.62f, true,
          slate);
    // choir (narrower, lower) at the back
    const float cw = nw * 0.7f, cl = s * 0.16f, ch = nh * 0.85f;
    const float cz = nz - nl * 0.5f - cl * 0.5f;
    box(lm.walls, {cw * 0.5f, ch * 0.5f, cl * 0.5f}, {0.f, ch * 0.5f, cz}, stone);
    gable(lm.roof, -cw * 0.5f - 0.2f, cw * 0.5f + 0.2f, cz - cl * 0.5f - 0.2f, cz + cl * 0.5f, ch, cw * 0.62f, true, slate);
    // buttresses + tall lancet windows along the nave
    const int bays = 4;
    for (int b = 0; b <= bays; ++b) {
        const float z = nz - nl * 0.5f + nl * static_cast<float>(b) / bays;
        for (int side = -1; side <= 1; side += 2) {
            box(lm.walls, {0.35f, nh * 0.42f, 0.4f}, {side * (nw * 0.5f + 0.3f), nh * 0.42f, z}, stone * 0.95f);
            if (b < bays) {
                const float wz = z + nl / bays * 0.5f;
                box(lm.details, {0.04f, nh * 0.22f, 0.32f}, {side * (nw * 0.5f + 0.02f), nh * 0.55f, wz}, glass);
            }
        }
    }
    // bell tower: square shaft + belfry openings + spire, in front of the nave (portal through it)
    const float tw = nw * 0.62f, th = s * 0.9f;
    const float tz = nz + nl * 0.5f + tw * 0.5f - 0.2f;
    box(lm.walls, {tw * 0.5f, th * 0.5f, tw * 0.5f}, {0.f, th * 0.5f, tz}, stone * 1.03f);
    for (int side = 0; side < 4; ++side) {
        const float ox = side == 0 ? tw * 0.5f + 0.02f : (side == 1 ? -tw * 0.5f - 0.02f : 0.f);
        const float oz = side == 2 ? tw * 0.5f + 0.02f : (side == 3 ? -tw * 0.5f - 0.02f : 0.f);
        const Vec3 half = side < 2 ? Vec3{0.03f, 0.9f, tw * 0.2f} : Vec3{tw * 0.2f, 0.9f, 0.03f};
        box(lm.details, half, {ox, th - 1.6f, tz + oz}, Vec3{0.05f, 0.05f, 0.06f});
    }
    const float spireH = s * 0.55f;
    pyramid(lm.roof, 0.f, tz, tw * 0.55f, th, spireH, slate);
    // cross on the spire, portal door
    box(lm.details, {0.05f, 0.7f, 0.05f}, {0.f, th + spireH + 0.6f, tz}, Vec3{0.75f, 0.62f, 0.25f});
    box(lm.details, {0.4f, 0.05f, 0.05f}, {0.f, th + spireH + 0.8f, tz}, Vec3{0.75f, 0.62f, 0.25f});
    box(lm.details, {tw * 0.2f, 1.4f, 0.05f}, {0.f, 1.4f, tz + tw * 0.5f + 0.03f}, wood);
    lm.height = th + spireH + 1.3f;
    return lm;
}

LandmarkMesh makeTemple(float lotSize, unsigned seed) {
    LandmarkMesh lm;
    const float s = std::max(6.f, lotSize);
    const Vec3 marble = Vec3{0.90f, 0.88f, 0.83f} * (0.96f + 0.06f * hash01(seed, 2));
    const Vec3 tiles{0.62f, 0.33f, 0.22f}, door{0.36f, 0.24f, 0.14f};
    // stepped podium (crepidoma): 3 steps
    const float pw = s * 0.62f, pl = s * 0.86f;
    float y = 0.f;
    for (int st = 0; st < 3; ++st) {
        const float shrink = 0.45f * st;
        box(lm.walls, {pw * 0.5f - shrink, 0.22f, pl * 0.5f - shrink}, {0.f, y + 0.22f, 0.f}, marble * (0.97f + 0.02f * st));
        y += 0.44f;
    }
    const float topW = pw - 0.9f * 2.f, topL = pl - 0.9f * 2.f;
    // peripteral colonnade: 6 columns front/back, 8..10 on the sides
    const int nFront = 6, nSide = std::max(8, static_cast<int>(topL / topW * 6.f) + 1);
    const float colH = s * 0.42f, colR = std::max(0.25f, topW / (nFront * 4.2f));
    const float inset = colR * 1.6f;
    auto colAt = [&](float x, float z) {
        appendCylinder(lm.details, x, z, y, y + colH, colR, 12, marble);
        box(lm.details, {colR * 1.25f, 0.12f, colR * 1.25f}, {x, y + colH - 0.12f, z}, marble); // capital
        box(lm.details, {colR * 1.2f, 0.08f, colR * 1.2f}, {x, y + 0.08f, z}, marble);          // base
    };
    for (int i = 0; i < nFront; ++i) {
        const float x = -topW * 0.5f + inset + (topW - 2.f * inset) * static_cast<float>(i) / (nFront - 1);
        colAt(x, topL * 0.5f - inset);
        colAt(x, -topL * 0.5f + inset);
    }
    for (int i = 1; i + 1 < nSide; ++i) {
        const float z = -topL * 0.5f + inset + (topL - 2.f * inset) * static_cast<float>(i) / (nSide - 1);
        colAt(topW * 0.5f - inset, z);
        colAt(-topW * 0.5f + inset, z);
    }
    // cella (inner sanctuary) with its door to the front
    const float cw = topW - inset * 5.f, cl = topL - inset * 6.f, chh = colH * 0.92f;
    box(lm.walls, {cw * 0.5f, chh * 0.5f, cl * 0.5f}, {0.f, y + chh * 0.5f, -inset * 0.5f}, marble * 0.96f);
    box(lm.details, {cw * 0.16f, chh * 0.32f, 0.05f}, {0.f, y + chh * 0.32f, cl * 0.5f - inset * 0.5f + 0.03f}, door);
    // entablature (architrave + frieze) + low pediment roof with clay tiles
    const float ey = y + colH;
    box(lm.walls, {topW * 0.5f, 0.45f, topL * 0.5f}, {0.f, ey + 0.45f, 0.f}, marble);
    const float roofH = topW * 0.18f; // ~20 deg pediment
    gable(lm.roof, -topW * 0.5f - 0.25f, topW * 0.5f + 0.25f, -topL * 0.5f - 0.25f, topL * 0.5f + 0.25f, ey + 0.9f, roofH,
          true, tiles);
    // marble tympanum faces in front of the tiled gable ends
    tri(lm.walls, {-topW * 0.5f, ey + 0.9f, topL * 0.5f + 0.27f}, {topW * 0.5f, ey + 0.9f, topL * 0.5f + 0.27f},
        {0.f, ey + 0.9f + roofH * 0.95f, topL * 0.5f + 0.27f}, marble);
    lm.height = ey + 0.9f + roofH;
    return lm;
}

LandmarkMesh makeEraLandmark(Era era, float lotSize, unsigned seed) {
    if (era == Era::Medieval) return makeChurch(lotSize, seed);
    if (era == Era::Antique) return makeTemple(lotSize, seed);
    return {};
}

MeshData makeCityWall(Era era, float halfExtent, int grid, float cellSize, const std::vector<int>& gateCells,
                      unsigned seed, float towerSpacing) {
    MeshData md;
    if (era == Era::Modern || halfExtent <= 0.f || grid <= 0) return md;
    const bool medieval = era == Era::Medieval;
    const Vec3 stone = medieval ? Vec3{0.42f, 0.40f, 0.37f} : Vec3{0.66f, 0.60f, 0.50f};
    const float wallH = medieval ? 5.5f : 4.5f, thick = 1.2f;
    const float towerW = medieval ? 2.6f : 2.4f, towerH = wallH + (medieval ? 2.8f : 1.6f);
    const float he = halfExtent + thick * 0.5f + 0.3f;
    // gate openings per side (0 = +x, 1 = -x, 2 = +z, 3 = -z): centre coordinate along the side
    struct Gap { int side; float c; };
    std::vector<Gap> gaps;
    for (int gi : gateCells) {
        if (gi < 0) continue;
        const int x = gi % grid, z = gi / grid;
        const float cxw = (static_cast<float>(x) - (grid - 1) * 0.5f) * cellSize;
        const float czw = (static_cast<float>(z) - (grid - 1) * 0.5f) * cellSize;
        if (x == grid - 1) gaps.push_back({0, czw});
        else if (x == 0) gaps.push_back({1, czw});
        else if (z == grid - 1) gaps.push_back({2, cxw});
        else if (z == 0) gaps.push_back({3, cxw});
    }
    const float gapHalf = cellSize * 0.32f;
    auto inGap = [&](int side, float t) {
        for (const Gap& g : gaps)
            if (g.side == side && std::fabs(t - g.c) < gapHalf) return true;
        return false;
    };
    auto sidePoint = [&](int side, float t, float off) -> Vec3 {
        switch (side) {
            case 0: return {he + off, 0.f, t};
            case 1: return {-he - off, 0.f, t};
            case 2: return {t, 0.f, he + off};
            default: return {t, 0.f, -he - off};
        }
    };
    unsigned k = 0;
    for (int side = 0; side < 4; ++side) {
        // wall pieces between gaps, 2 m long (merlons every second piece on the medieval wall)
        const float step = 2.f;
        for (float t = -he; t < he - 1e-3f; t += step) {
            const float tm = t + step * 0.5f;
            if (inGap(side, tm)) continue;
            const Vec3 c = sidePoint(side, tm, 0.f);
            const bool alongZ = side < 2;
            const float var = 0.86f + 0.2f * hash01(seed, ++k);
            const Vec3 half = alongZ ? Vec3{thick * 0.5f, wallH * 0.5f, step * 0.5f} : Vec3{step * 0.5f, wallH * 0.5f, thick * 0.5f};
            box(md, half, {c.x, wallH * 0.5f, c.z}, stone * var);
            // outer parapet: merlons (medieval) or a continuous low parapet (antique)
            const Vec3 po = sidePoint(side, tm, thick * 0.35f);
            if (medieval) {
                const Vec3 mh = alongZ ? Vec3{0.25f, 0.45f, 0.5f} : Vec3{0.5f, 0.45f, 0.25f};
                box(md, mh, {po.x, wallH + 0.45f, po.z}, stone * var * 0.97f);
            } else {
                const Vec3 ph = alongZ ? Vec3{0.2f, 0.35f, step * 0.5f} : Vec3{step * 0.5f, 0.35f, 0.2f};
                box(md, ph, {po.x, wallH + 0.35f, po.z}, stone * var);
            }
        }
        // towers: corners + spacing + both sides of every gate
        std::vector<float> towersAt;
        const int n = std::max(1, static_cast<int>(std::round(2.f * he / towerSpacing)));
        for (int i = 0; i <= n; ++i) towersAt.push_back(-he + 2.f * he * static_cast<float>(i) / n);
        for (const Gap& g : gaps)
            if (g.side == side) {
                towersAt.push_back(g.c - gapHalf - towerW * 0.4f);
                towersAt.push_back(g.c + gapHalf + towerW * 0.4f);
            }
        for (float t : towersAt) {
            if (inGap(side, t)) continue;
            const Vec3 c = sidePoint(side, t, 0.2f);
            box(md, {towerW * 0.5f, towerH * 0.5f, towerW * 0.5f}, {c.x, towerH * 0.5f, c.z}, stone * 0.98f);
            if (medieval) {
                // four corner merlons on the tower top
                for (int a = -1; a <= 1; a += 2)
                    for (int b = -1; b <= 1; b += 2)
                        box(md, {0.35f, 0.5f, 0.35f}, {c.x + a * (towerW * 0.5f - 0.35f), towerH + 0.5f,
                                                       c.z + b * (towerW * 0.5f - 0.35f)}, stone * 0.95f);
            }
        }
    }
    return md;
}

} // namespace fuhglgraphics::procedural
