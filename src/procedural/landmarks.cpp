#include "fuhglgraphics/procedural/landmarks.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include <fuhglgraphics/math/deterministic.hpp>

namespace dmath = fuhglgraphics::math::dmath; // P3: libm-free transcendentals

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

/// @brief Ashlar / rubble masonry on one wall face: courses of individual stones (staggered
/// joints, random lengths), every stone its own slightly irregular block (corners jittered a
/// few cm, so the wall looks hand-built, not cast) with its own tone; the joints show the
/// darker mortar core behind. The face spans `len` along `u` and `height` along +y from
/// `origin`; stones protrude along `n`.
void masonryFace(MeshData& md, const Vec3& origin, const Vec3& u, const Vec3& n, float len, float height,
                 const Vec3& stone, unsigned seed, float roughness) {
    unsigned k = seed * 7919u;
    float y = 0.f;
    int course = 0;
    while (y < height - 0.05f) {
        const float ch = std::min(height - y, 0.38f + 0.22f * hash01(seed, ++k));
        float x = (course % 2) ? -0.35f * hash01(seed, ++k) : 0.f; // staggered joints
        while (x < len - 0.02f) {
            const float bl = std::min(len - std::max(x, 0.f), 0.55f + 0.7f * hash01(seed, ++k));
            const float x0 = std::max(x, 0.f), x1 = x0 + bl;
            if (bl > 0.06f) {
                // one stone: 8 corners, the front ones jittered (rough, bulging face)
                const float gap = 0.035f; // mortar joint
                const float depth = 0.10f + 0.06f * hash01(seed, ++k);
                Vec3 c[8];
                for (int i = 0; i < 8; ++i) {
                    const float fx = (i & 1) ? x1 - gap : x0 + gap;
                    const float fy = (i & 2) ? y + ch - gap : y + gap;
                    const float fz = (i & 4) ? depth : 0.f;
                    const float jx = (hash01(seed, ++k) - 0.5f) * roughness;
                    const float jy = (hash01(seed, ++k) - 0.5f) * roughness;
                    const float jz = (i & 4) ? (hash01(seed, ++k) - 0.5f) * roughness * 1.5f : 0.f;
                    c[i] = origin + u * (fx + jx) + Vec3{0.f, fy + jy, 0.f} + n * (fz + jz);
                }
                const float tone = 0.8f + 0.35f * hash01(seed, ++k);
                const Vec3 col{stone.x * tone, stone.y * tone * (0.97f + 0.06f * hash01(seed, ++k)), stone.z * tone};
                // front, top, bottom, two ends (back is hidden by the core)
                quad(md, c[4], c[5], c[7], c[6], col);
                quad(md, c[6], c[7], c[3], c[2], col);
                quad(md, c[0], c[1], c[5], c[4], col);
                quad(md, c[0], c[4], c[6], c[2], col);
                quad(md, c[5], c[1], c[3], c[7], col);
            }
            x += bl;
        }
        y += ch;
        ++course;
    }
}

} // namespace

void appendCylinder(MeshData& md, float x, float z, float y0, float y1, float r, int sides, const Vec3& color) {
    sides = std::max(3, sides);
    const std::uint32_t base = static_cast<std::uint32_t>(md.vertexCount());
    for (int i = 0; i <= sides; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(sides);
        const Vec3 n{dmath::cos(a), 0.f, dmath::sin(a)};
        vtx(md, {x + n.x * r, y0, z + n.z * r}, n, color);
        vtx(md, {x + n.x * r, y1, z + n.z * r}, n, color);
    }
    for (int i = 0; i < sides; ++i) {
        const std::uint32_t a = base + static_cast<std::uint32_t>(2 * i);
        md.indices.insert(md.indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
    }
}

// ---------------------------------------------------------------------------------------
// shared ornament helpers (local to the landmark builders)
namespace {

/// fluted column shaft: 2*flutes-gon with alternating radius (Kanneluren)
void flutedShaft(MeshData& md, float x, float z, float y0, float y1, float r, int flutes, const Vec3& col) {
    const int sides = flutes * 2;
    const std::uint32_t base = static_cast<std::uint32_t>(md.vertexCount());
    for (int i = 0; i <= sides; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(sides);
        const float rr = (i % 2) ? r * 0.93f : r;
        const Vec3 n{dmath::cos(a), 0.f, dmath::sin(a)};
        // entasis: the shaft tapers slightly towards the top
        vtx(md, {x + n.x * rr, y0, z + n.z * rr}, n, col);
        vtx(md, {x + n.x * rr * 0.86f, y1, z + n.z * rr * 0.86f}, n, col * 0.98f);
    }
    for (int i = 0; i < sides; ++i) {
        const std::uint32_t a = base + static_cast<std::uint32_t>(2 * i);
        md.indices.insert(md.indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
    }
}

/// round disc (cylinder slab) — column bases, capitals, clock faces lying on their side
void disc(MeshData& md, float x, float z, float y0, float y1, float r, const Vec3& col) {
    appendCylinder(md, x, z, y0, y1, r, 16, col);
    // caps
    const std::uint32_t c0 = static_cast<std::uint32_t>(md.vertexCount());
    vtx(md, {x, y1, z}, {0.f, 1.f, 0.f}, col);
    for (int i = 0; i <= 16; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / 16.f;
        vtx(md, {x + dmath::cos(a) * r, y1, z + dmath::sin(a) * r}, {0.f, 1.f, 0.f}, col);
    }
    for (std::uint32_t i = 0; i < 16; ++i) md.indices.insert(md.indices.end(), {c0, c0 + 2 + i, c0 + 1 + i});
}

/// cone roof for round towers
void cone(MeshData& md, float x, float z, float y0, float h, float r, const Vec3& col) {
    for (int i = 0; i < 16; ++i) {
        const float a0 = 6.2831853f * static_cast<float>(i) / 16.f, a1 = 6.2831853f * static_cast<float>(i + 1) / 16.f;
        tri(md, {x + dmath::cos(a1) * r, y0, z + dmath::sin(a1) * r}, {x + dmath::cos(a0) * r, y0, z + dmath::sin(a0) * r},
            {x, y0 + h, z}, col);
    }
}

/// hipped roof (truncated pyramid to a ridge) over [x0,x1] x [z0,z1]
void hipRoof(MeshData& md, float x0, float x1, float z0, float z1, float y0, float h, const Vec3& col) {
    const float w = x1 - x0, d = z1 - z0;
    const float inset = std::min(w, d) * 0.5f;
    const bool alongX = w >= d;
    const Vec3 r0 = alongX ? Vec3{x0 + inset, y0 + h, 0.5f * (z0 + z1)} : Vec3{0.5f * (x0 + x1), y0 + h, z0 + inset};
    const Vec3 r1 = alongX ? Vec3{x1 - inset, y0 + h, 0.5f * (z0 + z1)} : Vec3{0.5f * (x0 + x1), y0 + h, z1 - inset};
    const Vec3 a{x0, y0, z1}, b{x1, y0, z1}, c{x1, y0, z0}, dd{x0, y0, z0};
    if (alongX) {
        quad(md, a, b, r1, r0, col);
        quad(md, c, dd, r0, r1, col);
        tri(md, b, c, r1, col);
        tri(md, dd, a, r0, col);
    } else {
        quad(md, b, c, r0, r1, col);
        quad(md, dd, a, r1, r0, col);
        tri(md, a, b, r1, col);
        tri(md, c, dd, r0, col);
    }
}

/// a row of window boxes along x on the +z (or -z) facade of a block
void windowRow(MeshData& md, float x0, float x1, float z, float y, float ww, float wh, int count, const Vec3& glass,
               const Vec3& frame, bool pointed) {
    for (int i = 0; i < count; ++i) {
        const float x = x0 + (x1 - x0) * (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
        box(md, {ww * 0.5f + 0.06f, wh * 0.5f + 0.06f, 0.03f}, {x, y, z}, frame);
        box(md, {ww * 0.5f, wh * 0.5f, 0.05f}, {x, y, z + (z > 0.f ? 0.02f : -0.02f)}, glass);
        if (pointed) pyramid(md, x, z, ww * 0.5f + 0.06f, y + wh * 0.5f, ww * 0.6f, frame);
    }
}


/// A doorway in one wall of a hollow room. side: 0 = +z, 1 = -z, 2 = +x, 3 = -x; `center` is the
/// world coordinate along the wall (x for sides 0/1, z for 2/3), `height` is measured from the floor.
struct Doorway { int side; float center, width, height; };

/// A rectangular opening (stairwell) in a floor or ceiling slab, in world x/z.
struct Hole { float x0, x1, z0, z1; };

/// Axis-aligned slab [x0,x1] x [z0,z1] from yBot to yTop with an optional rectangular opening: one box without a
/// hole, otherwise four boxes around it.
void slabBox(MeshData& md, float x0, float x1, float z0, float z1, float yBot, float yTop, const Vec3& col, const Hole* hole) {
    auto put = [&](float ax0, float ax1, float az0, float az1) {
        if (ax1 - ax0 < 0.01f || az1 - az0 < 0.01f) return;
        box(md, {(ax1 - ax0) * 0.5f, (yTop - yBot) * 0.5f, (az1 - az0) * 0.5f},
            {(ax0 + ax1) * 0.5f, (yTop + yBot) * 0.5f, (az0 + az1) * 0.5f}, col);
    };
    if (!hole) {
        put(x0, x1, z0, z1);
        return;
    }
    const float hx0 = std::max(x0, hole->x0), hx1 = std::min(x1, hole->x1);
    const float hz0 = std::max(z0, hole->z0), hz1 = std::min(z1, hole->z1);
    put(x0, hx0, z0, z1);
    put(hx1, x1, z0, z1);
    put(hx0, hx1, z0, hz0);
    put(hx0, hx1, hz1, z1);
}

/// Hollow, walkable room: four walls of thickness `t` from floor `y0` to `y1` (with the doorways cut
/// through, lintels above them), a floor slab in `lm.interior` and an optional ceiling (`ceilY` > 0,
/// a slab just below that height). The wall faces inside are the box faces, so no extra inner mesh.
void hollowRoom(LandmarkMesh& lm, float x0, float x1, float z0, float z1, float y0, float y1, float t,
                const Vec3& wallCol, const Vec3& floorCol, float ceilY, const std::vector<Doorway>& doors,
                const Hole* floorHole = nullptr, const Hole* ceilHole = nullptr) {
    auto run = [&](int side, float a0, float a1, float fixed, bool alongX) {
        // collect the doorways of this side, sorted, then fill the gaps and the lintels
        std::vector<Doorway> ds;
        for (const Doorway& d : doors) if (d.side == side) ds.push_back(d);
        std::sort(ds.begin(), ds.end(), [](const Doorway& a, const Doorway& b) { return a.center < b.center; });
        auto put = [&](float u0, float u1, float v0, float v1) {
            if (u1 - u0 < 0.01f || v1 - v0 < 0.01f) return;
            const Vec3 half = alongX ? Vec3{(u1 - u0) * 0.5f, (v1 - v0) * 0.5f, t * 0.5f}
                                     : Vec3{t * 0.5f, (v1 - v0) * 0.5f, (u1 - u0) * 0.5f};
            const Vec3 c = alongX ? Vec3{(u0 + u1) * 0.5f, (v0 + v1) * 0.5f, fixed} : Vec3{fixed, (v0 + v1) * 0.5f, (u0 + u1) * 0.5f};
            box(lm.walls, half, c, wallCol);
        };
        float cur = a0;
        for (const Doorway& d : ds) {
            const float d0 = std::max(a0, d.center - d.width * 0.5f), d1 = std::min(a1, d.center + d.width * 0.5f);
            put(cur, d0, y0, y1);
            put(d0, d1, y0 + d.height, y1); // lintel
            cur = d1;
        }
        put(cur, a1, y0, y1);
    };
    run(0, x0, x1, z1 - t * 0.5f, true);
    run(1, x0, x1, z0 + t * 0.5f, true);
    run(2, z0 + t, z1 - t, x1 - t * 0.5f, false);
    run(3, z0 + t, z1 - t, x0 + t * 0.5f, false);
    if (floorHole)
        slabBox(lm.interior, x0 + t, x1 - t, z0 + t, z1 - t, y0, y0 + 0.08f, floorCol, floorHole);
    else
        box(lm.interior, {(x1 - x0) * 0.5f - t, 0.04f, (z1 - z0) * 0.5f - t}, {(x0 + x1) * 0.5f, y0 + 0.04f, (z0 + z1) * 0.5f}, floorCol);
    if (ceilY > 0.f) {
        if (ceilHole)
            slabBox(lm.walls, x0, x1, z0, z1, ceilY - 0.2f, ceilY, wallCol * 0.95f, ceilHole);
        else
            box(lm.walls, {(x1 - x0) * 0.5f, 0.1f, (z1 - z0) * 0.5f}, {(x0 + x1) * 0.5f, ceilY - 0.1f, (z0 + z1) * 0.5f}, wallCol * 0.95f);
    }
}

/// One straight flight of solid steps (in `lm.interior`, so they count as walkable surface) from the floor top
/// `yFloor` up by `rise`, starting at x = xs and rising towards +x (dir = 1) or -x (dir = -1), centred on z = zc.
/// Returns the opening the slab above needs: it begins where the head would touch the ceiling and ends flush
/// with the last step, so the climber arrives on the upper floor.
Hole stairFlight(LandmarkMesh& lm, float xs, int dir, float zc, float width, float yFloor, float rise, const Vec3& col) {
    const float run = 0.28f;
    const int n = std::max(3, static_cast<int>(rise / 0.19f + 0.5f));
    const float r = rise / static_cast<float>(n);
    for (int k = 1; k < n; ++k) {
        const float xa = xs + dir * (k - 1) * run, xb = xs + dir * k * run;
        const float top = yFloor + k * r;
        box(lm.interior, {run * 0.5f, (top - yFloor + 0.04f) * 0.5f, width * 0.5f}, {(xa + xb) * 0.5f, (top + yFloor - 0.04f) * 0.5f, zc}, col);
    }
    // head room: the ceiling slab's underside is 0.28 m below the upper floor top
    const int kHole = std::max(1, static_cast<int>((rise - 2.18f) / r) + 1);
    const float hs = xs + dir * std::max(0, kHole - 2) * run, he = xs + dir * (n - 1) * run;
    return {std::min(hs, he), std::max(hs, he), zc - width * 0.5f, zc + width * 0.5f};
}

/// Hollow storeys with stairs: rooms [x0,x1] x [z0,z1] with wall thickness t, stacked from the floor level `yBase`
/// in storeys whose walls are `storeyH[i]` high, joined by zig-zag flights along the back (-z) wall (the first
/// flight rises towards +x, the next towards -x, ...). `firstDoors` are the doorways of the first storey. When the
/// plan is too small for the flights nothing is built and false is returned (the caller keeps its solid block).
bool stairStoreys(LandmarkMesh& lm, float x0, float x1, float z0, float z1, float t, float yBase,
                  const std::vector<float>& storeyH, const Vec3& wallCol, const Vec3& floorCol,
                  const std::vector<Doorway>& firstDoors) {
    const int count = static_cast<int>(storeyH.size());
    if (count < 2) return false;
    const float width = 1.2f, run = 0.28f;
    const float zA = z0 + t + 0.25f + width * 0.5f, zB = zA + width + 0.5f;
    const float xStart = x0 + t + 1.0f;
    auto steps = [](float rise) { return std::max(3, static_cast<int>(rise / 0.19f + 0.5f)); };
    // plan check: all flights have to fit between the side walls, and both lanes between back and front wall
    float xs = xStart, lo = xStart, hi = xStart;
    for (int f = 0; f + 1 < count; ++f) {
        const float xe = xs + ((f % 2 == 0) ? 1.f : -1.f) * (steps(storeyH[static_cast<std::size_t>(f)]) - 1) * run;
        lo = std::min({lo, xs, xe});
        hi = std::max({hi, xs, xe});
        xs = xe;
    }
    const float zTop = (count > 2 ? zB : zA) + width * 0.5f;
    if (lo < x0 + t + 0.3f || hi > x1 - t - 1.0f || zTop > z1 - t - 0.3f) return false;
    // flights bottom to top; each one's opening cuts the ceiling below and the floor above it
    std::vector<Hole> holes;
    xs = xStart;
    float yf = yBase;
    for (int f = 0; f + 1 < count; ++f) {
        const float rise = storeyH[static_cast<std::size_t>(f)];
        const int dir = (f % 2 == 0) ? 1 : -1;
        holes.push_back(stairFlight(lm, xs, dir, (f % 2 == 0) ? zA : zB, width, yf + 0.08f, rise, floorCol));
        xs += dir * (steps(rise) - 1) * run;
        yf += rise;
    }
    yf = yBase;
    for (int f = 0; f < count; ++f) {
        const float hh = storeyH[static_cast<std::size_t>(f)];
        const Hole* below = f > 0 ? &holes[static_cast<std::size_t>(f - 1)] : nullptr;
        const Hole* above = f + 1 < count ? &holes[static_cast<std::size_t>(f)] : nullptr;
        hollowRoom(lm, x0, x1, z0, z1, yf, yf + hh, t, wallCol, floorCol, yf + hh, f == 0 ? firstDoors : std::vector<Doorway>{},
                   below, above);
        yf += hh;
    }
    return true;
}

/// Door frame (two jambs + a lintel board) around a doorway, `depth` thick, on the wall face at z / x.
void doorFrame(LandmarkMesh& lm, bool alongX, float fixed, float center, float width, float y0, float height,
               float depth, const Vec3& col) {
    const float j = 0.12f;
    for (int sgn = -1; sgn <= 1; sgn += 2) {
        const float u = center + sgn * (width * 0.5f + j * 0.5f);
        const Vec3 half = alongX ? Vec3{j * 0.5f, height * 0.5f, depth} : Vec3{depth, height * 0.5f, j * 0.5f};
        box(lm.details, half, alongX ? Vec3{u, y0 + height * 0.5f, fixed} : Vec3{fixed, y0 + height * 0.5f, u}, col);
    }
    const Vec3 half = alongX ? Vec3{width * 0.5f + j, 0.1f, depth} : Vec3{depth, 0.1f, width * 0.5f + j};
    box(lm.details, half, alongX ? Vec3{center, y0 + height + 0.1f, fixed} : Vec3{fixed, y0 + height + 0.1f, center}, col);
}

} // namespace

LandmarkMesh makeChurch(float lotSize, unsigned seed) {
    LandmarkMesh lm;
    const float s = std::max(6.f, lotSize);
    const Vec3 stone = Vec3{0.62f, 0.58f, 0.52f} * (0.94f + 0.1f * hash01(seed, 1));
    const Vec3 trim = stone * 1.12f, dark{0.05f, 0.05f, 0.06f};
    const Vec3 slate{0.24f, 0.25f, 0.29f}, glass{0.18f, 0.24f, 0.46f}, gold{0.80f, 0.64f, 0.24f};
    // nave along z (portal at +z), choir apse behind (-z), bell tower in front of the portal
    const float nw = s * 0.36f, nl = s * 0.62f, nh = s * 0.38f;
    const float nz = -s * 0.06f;
    const float wt = 0.5f; // wall thickness of the hollow rooms
    const Vec3 flagstone = stone * 0.7f;
    // nave: hollow, doorways to the tower hall (front) and the choir (back)
    hollowRoom(lm, -nw * 0.5f, nw * 0.5f, nz - nl * 0.5f, nz + nl * 0.5f, 0.f, nh, wt, stone, flagstone, nh,
               {{0, 0.f, 2.4f, 3.6f}, {1, 0.f, 3.0f, 3.6f}});
    for (int side = -1; side <= 1; side += 2) // plinth along the long sides
        box(lm.walls, {0.07f, 0.25f, nl * 0.5f + 0.12f}, {side * (nw * 0.5f + 0.05f), 0.25f, nz}, stone * 0.85f);
    box(lm.details, {nw * 0.5f + 0.1f, 0.08f, nl * 0.5f + 0.1f}, {0.f, nh - 0.08f, nz}, trim);        // eaves cornice
    gable(lm.roof, -nw * 0.5f - 0.3f, nw * 0.5f + 0.3f, nz - nl * 0.5f - 0.2f, nz + nl * 0.5f + 0.2f, nh, nw * 0.62f, true,
          slate);
    // ridge cresting: small gilded crosses / finials along the ridge
    for (int i = 0; i < 5; ++i) {
        const float z = nz - nl * 0.4f + nl * 0.8f * static_cast<float>(i) / 4.f;
        box(lm.details, {0.05f, 0.18f, 0.05f}, {0.f, nh + nw * 0.62f + 0.16f, z}, gold);
    }
    // choir (narrower, lower) at the back with a three-sided apse
    const float cw = nw * 0.7f, cl = s * 0.16f, ch = nh * 0.85f;
    const float cz = nz - nl * 0.5f - cl * 0.5f;
    hollowRoom(lm, -cw * 0.5f, cw * 0.5f, cz - cl * 0.5f, cz + cl * 0.5f, 0.f, ch, wt, stone, flagstone, ch,
               {{0, 0.f, 3.0f, 3.6f}});
    gable(lm.roof, -cw * 0.5f - 0.2f, cw * 0.5f + 0.2f, cz - cl * 0.5f - 0.2f, cz + cl * 0.5f, ch, cw * 0.62f, true, slate);
    // buttresses with pinnacles (Fialen) + tall lancet windows with tracery frames along the nave
    const int bays = 4;
    for (int b = 0; b <= bays; ++b) {
        const float z = nz - nl * 0.5f + nl * static_cast<float>(b) / bays;
        for (int side = -1; side <= 1; side += 2) {
            const float bx = side * (nw * 0.5f + 0.3f);
            box(lm.walls, {0.35f, nh * 0.42f, 0.4f}, {bx, nh * 0.42f, z}, stone * 0.95f);
            box(lm.details, {0.18f, 0.35f, 0.18f}, {bx, nh * 0.84f + 0.35f, z}, trim);
            pyramid(lm.details, bx, z, 0.2f, nh * 0.84f + 0.7f, 1.1f, trim);
            if (b < bays) {
                const float wz = z + nl / bays * 0.5f;
                const float wx = side * (nw * 0.5f + 0.02f);
                box(lm.details, {0.06f, nh * 0.25f, 0.42f}, {wx, nh * 0.52f, wz}, trim);             // frame
                box(lm.details, {0.08f, nh * 0.22f, 0.32f}, {wx + side * 0.01f, nh * 0.52f, wz}, glass); // glass
                box(lm.details, {0.09f, nh * 0.22f, 0.03f}, {wx + side * 0.02f, nh * 0.52f, wz}, trim);  // mullion
                gable(lm.details, wx - 0.07f, wx + 0.07f, wz - 0.42f, wz + 0.42f, nh * 0.52f + nh * 0.25f, 0.55f, false, trim);
            }
        }
    }
    // bell tower: square shaft with string courses, belfry openings, clock, spire + corner pinnacles
    const float tw = nw * 0.62f, th = s * 0.9f;
    const float tz = nz + nl * 0.5f + tw * 0.5f - 0.2f;
    const float hallH = 5.f; // tower hall (vestibule) below the solid shaft
    hollowRoom(lm, -tw * 0.5f, tw * 0.5f, tz - tw * 0.5f, tz + tw * 0.5f, 0.f, hallH, wt, stone * 1.03f, flagstone, hallH,
               {{0, 0.f, 2.2f, 3.0f}, {1, 0.f, 2.4f, 3.6f}});
    box(lm.walls, {tw * 0.5f, (th - hallH) * 0.5f, tw * 0.5f}, {0.f, hallH + (th - hallH) * 0.5f, tz}, stone * 1.03f);
    for (int k = 1; k <= 3; ++k)
        box(lm.details, {tw * 0.5f + 0.08f, 0.07f, tw * 0.5f + 0.08f}, {0.f, th * k / 4.f, tz}, trim); // string courses
    for (int side = 0; side < 4; ++side) {
        const float ox = side == 0 ? tw * 0.5f + 0.02f : (side == 1 ? -tw * 0.5f - 0.02f : 0.f);
        const float oz = side == 2 ? tw * 0.5f + 0.02f : (side == 3 ? -tw * 0.5f - 0.02f : 0.f);
        const bool xs = side < 2;
        // twin belfry openings with louvres
        for (int k = -1; k <= 1; k += 2) {
            const float off = k * tw * 0.16f;
            const Vec3 half = xs ? Vec3{0.03f, 0.75f, tw * 0.1f} : Vec3{tw * 0.1f, 0.75f, 0.03f};
            box(lm.details, half, {ox + (xs ? 0.f : off), th - 1.4f, tz + oz + (xs ? off : 0.f)}, dark);
        }
        // clock face (gilded ring + dark dial) below the belfry
        const Vec3 cf = xs ? Vec3{0.03f, tw * 0.17f, tw * 0.17f} : Vec3{tw * 0.17f, tw * 0.17f, 0.03f};
        box(lm.details, cf, {ox, th - 3.2f, tz + oz}, gold);
        box(lm.details, cf * 0.82f, {ox + (xs ? (side == 0 ? 0.02f : -0.02f) : 0.f), th - 3.2f,
                                     tz + oz + (xs ? 0.f : (side == 2 ? 0.02f : -0.02f))}, Vec3{0.92f, 0.90f, 0.84f});
    }
    for (int a = -1; a <= 1; a += 2)
        for (int b = -1; b <= 1; b += 2)
            pyramid(lm.details, a * tw * 0.42f, tz + b * tw * 0.42f, 0.18f, th, 1.4f, trim); // corner pinnacles
    const float spireH = s * 0.55f;
    pyramid(lm.roof, 0.f, tz, tw * 0.5f, th, spireH, slate);
    box(lm.details, {0.05f, 0.7f, 0.05f}, {0.f, th + spireH + 0.6f, tz}, gold);
    box(lm.details, {0.4f, 0.05f, 0.05f}, {0.f, th + spireH + 0.8f, tz}, gold);
    // west portal: stepped archivolts (Gewände) around the door + rose window above
    const float pz = tz + tw * 0.5f;
    for (int k = 0; k < 3; ++k) // stepped frames around the open portal
        doorFrame(lm, true, pz + 0.02f * k, 0.f, 2.2f + 0.3f * k, 0.f, 3.0f + 0.1f * k, 0.05f + 0.03f * k, trim * (1.f - 0.05f * k));
    // rose window: ring of glass petals in a stone ring on the tower front
    const float rr = tw * 0.3f, ry = std::max(th * 0.45f, 3.9f + rr + 0.3f);
    for (int i = 0; i < 12; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / 12.f;
        box(lm.details, {0.1f, 0.1f, 0.03f}, {dmath::cos(a) * rr, ry + dmath::sin(a) * rr, pz + 0.04f}, trim);
        box(lm.details, {0.12f, 0.12f, 0.03f}, {dmath::cos(a) * rr * 0.55f, ry + dmath::sin(a) * rr * 0.55f, pz + 0.03f},
            i % 2 ? glass : Vec3{0.55f, 0.12f, 0.12f});
    }
    box(lm.details, {rr * 0.22f, rr * 0.22f, 0.03f}, {0.f, ry, pz + 0.04f}, gold);
    lm.height = th + spireH + 1.3f;
    return lm;
}

LandmarkMesh makeTemple(float lotSize, unsigned seed) {
    LandmarkMesh lm;
    const float s = std::max(6.f, lotSize);
    const Vec3 marble = Vec3{0.90f, 0.88f, 0.83f} * (0.96f + 0.06f * hash01(seed, 2));
    const Vec3 shade = marble * 0.82f, tiles{0.62f, 0.33f, 0.22f};
    const Vec3 paint{0.20f, 0.30f, 0.55f}, red{0.55f, 0.16f, 0.12f}, bronze{0.55f, 0.42f, 0.22f};
    // stepped podium (crepidoma): 3 steps + a front stair
    const float pw = s * 0.62f, pl = s * 0.86f;
    float y = 0.f;
    for (int st = 0; st < 3; ++st) {
        const float shrink = 0.45f * st;
        box(lm.walls, {pw * 0.5f - shrink, 0.22f, pl * 0.5f - shrink}, {0.f, y + 0.22f, 0.f}, marble * (0.97f + 0.02f * st));
        y += 0.44f;
    }
    // front stair: seven low steps from the ground up to the top tier (the tiers are too high to climb one by one)
    for (int st = 0; st < 6; ++st) {
        const float top = y / 7.f * static_cast<float>(st + 1), zEdge = pl * 0.5f - 0.9f + 0.4f * static_cast<float>(5 - st);
        box(lm.walls, {pw * 0.3f, top * 0.5f, 0.2f}, {0.f, top * 0.5f, zEdge + 0.2f}, marble * 1.01f);
    }
    const float topW = pw - 0.9f * 2.f, topL = pl - 0.9f * 2.f;
    // peripteral colonnade: fluted shafts with base (torus discs) and Doric capital
    // (echinus disc + square abacus)
    const int nFront = 6, nSide = std::max(8, static_cast<int>(topL / topW * 6.f) + 1);
    const float colH = s * 0.42f, colR = std::max(0.25f, topW / (nFront * 4.2f));
    const float inset = colR * 1.6f;
    auto colAt = [&](float x, float z) {
        disc(lm.details, x, z, y, y + 0.12f, colR * 1.25f, marble);
        disc(lm.details, x, z, y + 0.12f, y + 0.22f, colR * 1.1f, marble);
        flutedShaft(lm.details, x, z, y + 0.22f, y + colH - 0.32f, colR, 10, marble);
        disc(lm.details, x, z, y + colH - 0.32f, y + colH - 0.2f, colR * 1.15f, marble);           // echinus
        box(lm.details, {colR * 1.35f, 0.1f, colR * 1.35f}, {x, y + colH - 0.1f, z}, marble); // abacus
    };
    for (int i = 0; i < nFront; ++i) {
        const float x = -topW * 0.5f + inset + (topW - 2.f * inset) * static_cast<float>(i) / (nFront - 1);
        if (i != nFront / 2 - 1 && i != nFront / 2) colAt(x, topL * 0.5f - inset); // wide middle bay in front of the door
        colAt(x, -topL * 0.5f + inset);
    }
    for (int i = 1; i + 1 < nSide; ++i) {
        const float z = -topL * 0.5f + inset + (topL - 2.f * inset) * static_cast<float>(i) / (nSide - 1);
        colAt(topW * 0.5f - inset, z);
        colAt(-topW * 0.5f + inset, z);
    }
    // cella with antae pilasters and a bronze-studded door
    const float cw = topW - inset * 5.f, cl = topL - inset * 6.f, chh = colH * 0.92f;
    const float doorW = std::min(2.2f, cw * 0.34f), doorH = std::min(chh * 0.7f, 3.4f);
    hollowRoom(lm, -cw * 0.5f, cw * 0.5f, -inset * 0.5f - cl * 0.5f, -inset * 0.5f + cl * 0.5f, y, y + chh, 0.4f,
               marble * 0.96f, marble * 0.8f, y + chh, {{0, 0.f, doorW, doorH}});
    for (int a = -1; a <= 1; a += 2)
        box(lm.details, {0.18f, chh * 0.5f, 0.18f}, {a * (cw * 0.5f), y + chh * 0.5f, cl * 0.5f - inset * 0.5f}, marble);
    doorFrame(lm, true, cl * 0.5f - inset * 0.5f + 0.03f, 0.f, doorW, y, doorH, 0.06f, bronze); // open doorway
    // entablature: architrave, frieze with triglyphs + painted metopes, cornice with dentils
    const float ey = y + colH;
    box(lm.walls, {topW * 0.5f, 0.3f, topL * 0.5f}, {0.f, ey + 0.3f, 0.f}, marble);          // architrave
    box(lm.walls, {topW * 0.5f - 0.02f, 0.32f, topL * 0.5f - 0.02f}, {0.f, ey + 0.92f, 0.f}, marble * 0.97f); // frieze
    for (int face = -1; face <= 1; face += 2) {
        const int nTri = nFront * 2 - 1;
        for (int i = 0; i < nTri; ++i) {
            const float x = -topW * 0.5f + 0.2f + (topW - 0.4f) * static_cast<float>(i) / (nTri - 1);
            box(lm.details, {0.14f, 0.3f, 0.03f}, {x, ey + 0.92f, face * (topL * 0.5f + 0.01f)}, shade); // triglyph
            if (i + 1 < nTri)
                box(lm.details, {0.12f, 0.2f, 0.02f},
                    {x + (topW - 0.4f) / (nTri - 1) * 0.5f, ey + 0.92f, face * (topL * 0.5f)},
                    (i % 2) ? paint : red); // painted metope
        }
    }
    box(lm.walls, {topW * 0.5f + 0.25f, 0.1f, topL * 0.5f + 0.25f}, {0.f, ey + 1.34f, 0.f}, marble); // cornice
    for (float x = -topW * 0.5f; x <= topW * 0.5f; x += 0.32f)
        for (int face = -1; face <= 1; face += 2)
            box(lm.details, {0.07f, 0.07f, 0.07f}, {x, ey + 1.17f, face * (topL * 0.5f + 0.12f)}, marble); // dentils
    // low pediment roof with clay tiles, marble tympanum with a relief band, acroteria
    const float roofY = ey + 1.44f;
    const float roofH = topW * 0.18f; // ~20 deg pediment
    gable(lm.roof, -topW * 0.5f - 0.3f, topW * 0.5f + 0.3f, -topL * 0.5f - 0.3f, topL * 0.5f + 0.3f, roofY, roofH, true,
          tiles);
    for (int face = -1; face <= 1; face += 2) {
        const float zf = face * (topL * 0.5f + 0.31f);
        if (face > 0)
            tri(lm.walls, {-topW * 0.5f, roofY, zf}, {topW * 0.5f, roofY, zf}, {0.f, roofY + roofH * 0.95f, zf}, marble);
        else
            tri(lm.walls, {topW * 0.5f, roofY, zf}, {-topW * 0.5f, roofY, zf}, {0.f, roofY + roofH * 0.95f, zf}, marble);
        // relief figures in the tympanum (sculpture group: stepped heights toward the middle)
        for (int i = -3; i <= 3; ++i) {
            const float fh = roofH * 0.7f * (1.f - std::fabs(static_cast<float>(i)) / 4.2f);
            if (fh < 0.2f) continue;
            box(lm.details, {0.12f, fh * 0.5f, 0.06f}, {i * topW * 0.11f, roofY + 0.1f + fh * 0.5f, zf + face * 0.05f}, marble * 1.05f);
        }
        // acroteria: palmette on the apex, griffins (blocks) at the corners
        pyramid(lm.details, 0.f, zf, 0.25f, roofY + roofH, 0.9f, bronze);
        for (int a = -1; a <= 1; a += 2) box(lm.details, {0.2f, 0.3f, 0.2f}, {a * (topW * 0.5f + 0.1f), roofY + 0.3f, zf}, bronze);
    }
    lm.height = roofY + roofH + 0.9f;
    return lm;
}

LandmarkMesh makeManor(Era era, float lotSize, unsigned seed) {
    // Herrenhaus: symmetric two/three-storey block, central projection (Risalit) with a
    // pediment, regular windows with frames, hipped roof with chimneys, entrance stair
    LandmarkMesh lm;
    const float s = std::max(6.f, lotSize);
    const bool antique = era == Era::Antique;
    const Vec3 wall = antique ? Vec3{0.88f, 0.82f, 0.70f} : Vec3{0.86f, 0.80f, 0.66f} * (0.95f + 0.08f * hash01(seed, 3));
    const Vec3 trim{0.93f, 0.92f, 0.88f}, roof = antique ? Vec3{0.60f, 0.32f, 0.21f} : Vec3{0.26f, 0.27f, 0.31f};
    const Vec3 glass{0.22f, 0.28f, 0.40f};
    const int floors = era == Era::Medieval ? 2 : 3;
    const float fh = 3.1f, w = s * 0.84f, d = s * 0.5f, h = floors * fh;
    // ground storey: a hollow hall (the doorway sits behind the central projection), storeys above stay solid
    const float baseH = 0.7f;
    box(lm.walls, {w * 0.5f + 0.1f, baseH * 0.5f, d * 0.5f + 0.1f}, {0.f, baseH * 0.5f, 0.f}, wall * 0.8f); // rusticated base = floor
    // with room for stairs every storey is hollow and reachable, otherwise the upper storeys stay solid
    std::vector<float> storeys{fh - baseH};
    for (int f = 1; f < floors; ++f) storeys.push_back(fh);
    if (!stairStoreys(lm, -w * 0.5f, w * 0.5f, -d * 0.5f, d * 0.5f, 0.5f, baseH, storeys, wall, Vec3{0.45f, 0.36f, 0.28f},
                      {{0, 0.f, 1.6f, 2.1f}})) {
        hollowRoom(lm, -w * 0.5f, w * 0.5f, -d * 0.5f, d * 0.5f, baseH, fh, 0.5f, wall, Vec3{0.45f, 0.36f, 0.28f}, fh,
                   {{0, 0.f, 1.6f, 2.1f}});
        box(lm.walls, {w * 0.5f, (h - fh) * 0.5f, d * 0.5f}, {0.f, fh + (h - fh) * 0.5f, 0.f}, wall);
    }
    for (int f = 1; f <= floors; ++f)
        for (int a = -1; a <= 1; a += 2) { // cornices: a ring around the facade (hollow, so it does not close the rooms)
            box(lm.details, {w * 0.5f + 0.06f, 0.07f, 0.16f}, {0.f, f * fh - 0.05f, a * (d * 0.5f - 0.04f)}, trim);
            box(lm.details, {0.16f, 0.07f, d * 0.5f + 0.06f}, {a * (w * 0.5f - 0.04f), f * fh - 0.05f, 0.f}, trim);
        }
    // central projection with pediment
    const float rw = w * 0.3f;
    // projection: two jambs beside the doorway on the ground storey, solid above
    for (int a = -1; a <= 1; a += 2)
        box(lm.walls, {(rw * 0.5f - 0.8f) * 0.5f, fh * 0.5f, 0.35f}, {a * (0.8f + (rw * 0.5f - 0.8f) * 0.5f), fh * 0.5f, d * 0.5f + 0.3f},
            wall * 1.03f);
    box(lm.walls, {rw * 0.5f, (h - fh) * 0.5f, 0.35f}, {0.f, fh + (h - fh) * 0.5f, d * 0.5f + 0.3f}, wall * 1.03f);
    box(lm.walls, {0.8f, (fh - baseH - 2.1f) * 0.5f, 0.35f}, {0.f, baseH + 2.1f + (fh - baseH - 2.1f) * 0.5f, d * 0.5f + 0.3f}, wall * 1.03f); // lintel
    box(lm.walls, {0.8f, baseH * 0.5f, 0.3f}, {0.f, baseH * 0.5f, d * 0.5f + 0.4f}, wall * 0.8f); // threshold between base and stair
    gable(lm.walls, -rw * 0.5f - 0.1f, rw * 0.5f + 0.1f, d * 0.5f - 0.05f, d * 0.5f + 0.7f, h, rw * 0.22f, false, trim);
    for (int a = -1; a <= 1; a += 2)
        box(lm.details, {0.16f, h * 0.5f, 0.06f}, {a * rw * 0.42f, h * 0.5f, d * 0.5f + 0.66f}, trim); // pilasters
    for (int a = -1; a <= 1; a += 2)
        box(lm.details, {0.12f, h * 0.5f, 0.12f}, {a * w * 0.5f, h * 0.5f, d * 0.5f}, trim); // corner quoins
    // windows on both long facades, every storey (door in the middle of the ground floor)
    const int nw = 7;
    for (int face = -1; face <= 1; face += 2)
        for (int f = 0; f < floors; ++f) {
            const float zf = face * (d * 0.5f + (face > 0 ? 0.02f : 0.02f));
            for (int i = 0; i < nw; ++i) {
                const float x = -w * 0.5f + w * (static_cast<float>(i) + 0.5f) / nw;
                if (face > 0 && std::fabs(x) < rw * 0.5f) {
                    if (f == 0) continue; // the portal
                    const float zr = d * 0.5f + 0.67f;
                    box(lm.details, {0.42f, 0.78f, 0.03f}, {x, f * fh + 1.6f, zr}, trim);
                    box(lm.details, {0.34f, 0.7f, 0.05f}, {x, f * fh + 1.6f, zr + 0.02f}, glass);
                    continue;
                }
                box(lm.details, {0.42f, 0.78f, 0.03f}, {x, f * fh + 1.6f, zf}, trim);
                box(lm.details, {0.34f, 0.7f, 0.05f}, {x, f * fh + 1.6f, zf + face * 0.02f}, glass);
                box(lm.details, {0.48f, 0.06f, 0.06f}, {x, f * fh + 2.45f, zf}, trim); // window pediment
            }
        }
    doorFrame(lm, true, d * 0.5f + 0.66f, 0.f, 1.6f, baseH, 2.1f, 0.05f, trim);
    for (int st = 0; st < 3; ++st)
        box(lm.walls, {rw * 0.4f - 0.2f * st, 0.12f, 0.5f - 0.15f * st}, {0.f, 0.12f + 0.24f * st, d * 0.5f + 1.1f - 0.15f * st},
            trim * 0.95f);
    hipRoof(lm.roof, -w * 0.5f - 0.35f, w * 0.5f + 0.35f, -d * 0.5f - 0.35f, d * 0.5f + 0.35f, h, d * 0.45f, roof);
    for (int a = -1; a <= 1; a += 2) box(lm.details, {0.3f, 0.9f, 0.3f}, {a * w * 0.32f, h + d * 0.35f, 0.f}, wall * 0.9f);
    lm.height = h + d * 0.45f;
    return lm;
}

LandmarkMesh makeMarketHall(Era era, float lotSize, unsigned seed) {
    LandmarkMesh lm;
    const float s = std::max(6.f, lotSize);
    if (era == Era::Medieval) {
        // Rathaus/Markthalle: open arcade hall on stone arches, half-timbered upper hall, steep roof
        const Vec3 stone{0.60f, 0.56f, 0.50f}, plaster{0.88f, 0.84f, 0.74f}, beam{0.20f, 0.13f, 0.08f};
        const Vec3 roof{0.55f, 0.26f, 0.18f};
        const float w = s * 0.8f, d = s * 0.5f, gh = 3.2f, uh = 3.4f;
        const int bays = 5;
        for (int i = 0; i <= bays; ++i)
            for (int face = -1; face <= 1; face += 2) {
                const float x = -w * 0.5f + w * static_cast<float>(i) / bays;
                box(lm.walls, {0.35f, gh * 0.5f, 0.35f}, {x, gh * 0.5f, face * d * 0.5f}, stone);
            }
        box(lm.walls, {w * 0.5f, 0.35f, d * 0.5f}, {0.f, gh + 0.35f, 0.f}, stone); // floor slab over the arcade
        box(lm.walls, {w * 0.5f, uh * 0.5f, d * 0.5f}, {0.f, gh + 0.7f + uh * 0.5f, 0.f}, plaster);
        // half-timbering on the long sides of the upper hall
        for (int face = -1; face <= 1; face += 2) {
            const float zf = face * (d * 0.5f + 0.03f);
            for (int i = 0; i <= bays * 2; ++i)
                box(lm.details, {0.07f, uh * 0.5f, 0.03f}, {-w * 0.5f + w * i / (bays * 2.f), gh + 0.7f + uh * 0.5f, zf}, beam);
            for (float yy : {gh + 0.75f, gh + 0.7f + uh * 0.5f, gh + 0.65f + uh})
                box(lm.details, {w * 0.5f, 0.06f, 0.03f}, {0.f, yy, zf}, beam);
            windowRow(lm.details, -w * 0.5f, w * 0.5f, zf + face * 0.02f, gh + 0.7f + uh * 0.6f, 0.5f, 0.8f, bays, {0.20f, 0.25f, 0.35f},
                      beam, false);
        }
        gable(lm.roof, -w * 0.5f - 0.3f, w * 0.5f + 0.3f, -d * 0.5f - 0.3f, d * 0.5f + 0.3f, gh + 0.7f + uh, d * 0.9f, false, roof);
        // ridge turret with a bell
        box(lm.walls, {0.5f, 0.9f, 0.5f}, {0.f, gh + 0.7f + uh + d * 0.9f, 0.f}, plaster);
        pyramid(lm.roof, 0.f, 0.f, 0.6f, gh + 0.7f + uh + d * 0.9f + 0.9f, 1.8f, roof * 0.8f);
        lm.height = gh + 0.7f + uh + d * 0.9f + 2.7f;
        (void)seed;
        return lm;
    }
    if (era == Era::Antique) {
        // basilica: long hall with a raised clerestory nave, colonnaded porch, tiled roofs
        const Vec3 marble{0.88f, 0.85f, 0.78f}, tiles{0.62f, 0.33f, 0.22f}, dark{0.08f, 0.07f, 0.06f};
        const float w = s * 0.86f, d = s * 0.5f, h = 4.2f, ch = 3.f;
        box(lm.walls, {w * 0.5f, 0.3f, d * 0.5f + 0.6f}, {0.f, 0.3f, 0.f}, marble * 0.95f);
        // two steps up to the porch (the base is 0.6 m high)
        box(lm.walls, {2.2f, 0.2f, 0.175f}, {0.f, 0.2f, d * 0.5f + 0.6f + 0.175f}, marble * 0.97f);
        box(lm.walls, {2.2f, 0.1f, 0.175f}, {0.f, 0.1f, d * 0.5f + 0.6f + 0.525f}, marble * 0.97f);
        hollowRoom(lm, -w * 0.5f + 0.2f, w * 0.5f - 0.2f, -d * 0.5f + 0.6f, d * 0.5f - 0.6f, 0.6f, 0.6f + h, 0.5f, marble,
                   marble * 0.8f, 0.6f + h, {{0, 0.f, 3.2f, 3.4f}});
        box(lm.walls, {w * 0.5f - 0.2f, ch * 0.5f, d * 0.22f}, {0.f, 0.6f + h + ch * 0.5f, 0.f}, marble * 0.97f);
        for (int i = 0; i < 10; ++i) {
            const float x = -w * 0.5f + 0.4f + (w - 0.8f) * static_cast<float>(i) / 9.f;
            if (i != 4 && i != 5) { // the two middle columns are left out: a wide bay in front of the door
                flutedShaft(lm.details, x, d * 0.5f - 0.1f, 0.6f, 0.6f + h, 0.22f, 8, marble);
                box(lm.details, {0.28f, 0.08f, 0.28f}, {x, 0.6f + h + 0.08f, d * 0.5f - 0.1f}, marble);
            }
            if (i < 9) box(lm.details, {0.25f, 0.45f, 0.03f}, {x + (w - 0.8f) / 18.f, 0.6f + h + ch * 0.5f, d * 0.22f + 0.02f}, dark);
        }
        box(lm.walls, {w * 0.5f, 0.15f, d * 0.5f}, {0.f, 0.6f + h + 0.2f, 0.f}, marble);
        gable(lm.roof, -w * 0.5f - 0.2f, w * 0.5f + 0.2f, -d * 0.22f - 0.2f, d * 0.22f + 0.2f, 0.6f + h + ch, d * 0.18f, false, tiles);
        hipRoof(lm.roof, -w * 0.5f - 0.2f, w * 0.5f + 0.2f, d * 0.22f, d * 0.5f + 0.4f, 0.6f + h + 0.35f, 0.6f, tiles);
        hipRoof(lm.roof, -w * 0.5f - 0.2f, w * 0.5f + 0.2f, -d * 0.5f - 0.4f, -d * 0.22f, 0.6f + h + 0.35f, 0.6f, tiles);
        lm.height = 0.6f + h + ch + d * 0.18f;
        (void)seed;
        return lm;
    }
    // modern shopping hall: glass curtain wall on a steel frame, flat roof, signage band, canopy
    const Vec3 steel{0.55f, 0.57f, 0.60f}, glass{0.30f, 0.42f, 0.52f}, sign{0.85f, 0.25f, 0.15f}, roof{0.30f, 0.30f, 0.32f};
    const float w = s * 0.9f, d = s * 0.7f, h = 7.f;
    hollowRoom(lm, -w * 0.5f, w * 0.5f, -d * 0.5f, d * 0.5f, 0.f, h, 0.3f, glass, steel * 0.7f, h, {{0, 0.f, 5.f, 3.2f}});
    for (int i = 0; i <= 12; ++i) {
        const float x = -w * 0.5f + w * static_cast<float>(i) / 12.f;
        for (int face = -1; face <= 1; face += 2) {
            if (face > 0 && std::fabs(x) < 2.7f) continue; // keep the doorway free
            box(lm.details, {0.06f, h * 0.5f, 0.06f}, {x, h * 0.5f, face * (d * 0.5f + 0.03f)}, steel);
        }
    }
    for (float yy : {h * 0.33f, h * 0.66f})
        for (int face = -1; face <= 1; face += 2) {
            if (face > 0 && yy < 3.3f) continue; // keep the doorway free
            box(lm.details, {w * 0.5f, 0.05f, 0.05f}, {0.f, yy, face * (d * 0.5f + 0.04f)}, steel);
        }
    box(lm.roof, {w * 0.5f + 0.3f, 0.25f, d * 0.5f + 0.3f}, {0.f, h + 0.25f, 0.f}, roof);
    box(lm.details, {w * 0.3f, 0.55f, 0.08f}, {0.f, h - 0.9f, d * 0.5f + 0.1f}, sign);
    box(lm.roof, {w * 0.25f, 0.08f, 1.4f}, {0.f, 3.2f, d * 0.5f + 1.4f}, steel); // entrance canopy
    (void)seed;
    lm.height = h + 0.5f;
    return lm;
}

LandmarkMesh makeSchool(float lotSize, unsigned seed) {
    // modern school: long three-storey wing with ribbon windows, stair tower, flat roof,
    // entrance canopy, clock on the stair tower
    LandmarkMesh lm;
    const float s = std::max(6.f, lotSize);
    const Vec3 wall = Vec3{0.84f, 0.74f, 0.56f} * (0.95f + 0.08f * hash01(seed, 5)), band{0.32f, 0.34f, 0.38f};
    const Vec3 glass{0.30f, 0.40f, 0.52f}, roof{0.36f, 0.36f, 0.38f}, white{0.92f, 0.92f, 0.90f};
    const float w = s * 0.9f, d = s * 0.38f, fh = 3.3f;
    const int floors = 3;
    // hollow storeys with stairs, entrance in the front (under the canopy); solid when the plan is too small
    if (!stairStoreys(lm, -w * 0.5f, w * 0.5f, -d * 0.5f, d * 0.5f, 0.4f, 0.f, std::vector<float>(static_cast<std::size_t>(floors), fh),
                      wall, band * 0.8f, {{0, -w * 0.15f, 2.4f, 2.5f}})) {
        hollowRoom(lm, -w * 0.5f, w * 0.5f, -d * 0.5f, d * 0.5f, 0.f, fh, 0.4f, wall, band * 0.8f, fh, {{0, -w * 0.15f, 2.4f, 2.5f}});
        box(lm.walls, {w * 0.5f, (floors - 1) * fh * 0.5f, d * 0.5f}, {0.f, fh + (floors - 1) * fh * 0.5f, 0.f}, wall);
    }
    doorFrame(lm, true, d * 0.5f + 0.03f, -w * 0.15f, 2.4f, 0.f, 2.5f, 0.05f, white);
    for (int f = 0; f < floors; ++f)
        for (int face = -1; face <= 1; face += 2) {
            if (f == 0 && face > 0) continue; // the entrance floor has a plain front with the doorway
            box(lm.details, {w * 0.5f - 0.4f, 0.55f, 0.03f}, {0.f, f * fh + 1.6f, face * (d * 0.5f + 0.02f)}, band);
            box(lm.details, {w * 0.5f - 0.5f, 0.45f, 0.05f}, {0.f, f * fh + 1.6f, face * (d * 0.5f + 0.03f)}, glass);
            for (int i = 0; i <= 10; ++i)
                box(lm.details, {0.04f, 0.46f, 0.06f}, {-w * 0.5f + 0.5f + (w - 1.f) * i / 10.f, f * fh + 1.6f, face * (d * 0.5f + 0.04f)}, white);
        }
    box(lm.roof, {w * 0.5f + 0.25f, 0.2f, d * 0.5f + 0.25f}, {0.f, floors * fh + 0.2f, 0.f}, roof);
    // stair tower with a clock and the school's name band
    const float tx = w * 0.5f - 1.6f;
    box(lm.walls, {1.4f, (floors + 1) * fh * 0.5f, 1.4f}, {tx, (floors + 1) * fh * 0.5f, d * 0.5f + 0.6f}, wall * 0.92f);
    box(lm.details, {0.6f, 0.6f, 0.04f}, {tx, (floors + 0.5f) * fh, d * 0.5f + 2.02f}, white);
    box(lm.details, {0.05f, 0.4f, 0.05f}, {tx, (floors + 0.5f) * fh + 0.1f, d * 0.5f + 2.06f}, band);
    box(lm.details, {w * 0.2f, 0.25f, 0.05f}, {-w * 0.15f, floors * fh - 0.5f, d * 0.5f + 0.06f}, Vec3{0.15f, 0.30f, 0.55f});
    box(lm.roof, {2.2f, 0.1f, 1.2f}, {-w * 0.15f, 3.0f, d * 0.5f + 1.2f}, band); // entrance canopy
    lm.height = (floors + 1) * fh;
    return lm;
}

LandmarkMesh makeCastle(Era era, float size, unsigned seed) {
    // Burg: square keep (Bergfried) with crenellations, palas hall, curtain wall ring with
    // round corner towers (conical roofs), gatehouse. Antique: a Roman castrum-like fort
    // (square towers, no cones). Modern: a palace (Schloss) — long U-shaped baroque wings.
    LandmarkMesh lm;
    const float s = std::max(16.f, size);
    if (era == Era::Modern) {
        const Vec3 wall{0.90f, 0.86f, 0.74f}, trim{0.95f, 0.94f, 0.90f}, roof{0.24f, 0.36f, 0.32f}, glass{0.22f, 0.28f, 0.40f};
        const float h = 9.5f, d = 6.f;
        auto wing = [&](float x0, float x1, float z0, float z1, bool hall = false) {
            if (hall) { // the main wing has a hollow ground storey with the entrance in the middle of the courtyard side
                const float gh = 4.5f;
                if (!stairStoreys(lm, x0, x1, z0, z1, 0.6f, 0.f, {gh, h - gh}, wall, wall * 0.6f, {{0, 0.f, 2.6f, 3.4f}})) {
                    hollowRoom(lm, x0, x1, z0, z1, 0.f, gh, 0.6f, wall, wall * 0.6f, gh, {{0, 0.f, 2.6f, 3.4f}});
                    box(lm.walls, {0.5f * (x1 - x0), (h - gh) * 0.5f, 0.5f * (z1 - z0)}, {0.5f * (x0 + x1), gh + (h - gh) * 0.5f, 0.5f * (z0 + z1)}, wall);
                }
            } else {
                box(lm.walls, {0.5f * (x1 - x0), h * 0.5f, 0.5f * (z1 - z0)}, {0.5f * (x0 + x1), h * 0.5f, 0.5f * (z0 + z1)}, wall);
            }
            hipRoof(lm.roof, x0 - 0.3f, x1 + 0.3f, z0 - 0.3f, z1 + 0.3f, h, 3.2f, roof);
            box(lm.details, {0.5f * (x1 - x0) + 0.08f, 0.1f, 0.5f * (z1 - z0) + 0.08f}, {0.5f * (x0 + x1), h - 0.1f, 0.5f * (z0 + z1)}, trim);
        };
        wing(-s * 0.5f, s * 0.5f, -d * 0.5f, d * 0.5f, true);
        wing(-s * 0.5f, -s * 0.5f + d, d * 0.5f, s * 0.45f);
        wing(s * 0.5f - d, s * 0.5f, d * 0.5f, s * 0.45f);
        windowRow(lm.details, -s * 0.5f, -2.2f, d * 0.5f + 0.03f, 2.2f, 0.7f, 1.6f, 6, glass, trim, false);
        windowRow(lm.details, 2.2f, s * 0.5f, d * 0.5f + 0.03f, 2.2f, 0.7f, 1.6f, 6, glass, trim, false);
        doorFrame(lm, true, d * 0.5f + 0.03f, 0.f, 2.6f, 0.f, 3.4f, 0.06f, trim);
        windowRow(lm.details, -s * 0.5f, s * 0.5f, d * 0.5f + 0.03f, 6.5f, 0.7f, 1.6f, 14, glass, trim, false);
        disc(lm.roof, 0.f, 0.f, h + 2.f, h + 4.5f, 2.2f, roof); // central dome drum
        cone(lm.roof, 0.f, 0.f, h + 4.5f, 2.5f, 2.3f, roof);
        lm.height = h + 7.f;
        (void)seed;
        return lm;
    }
    const bool medieval = era == Era::Medieval;
    const Vec3 stone = medieval ? Vec3{0.50f, 0.48f, 0.44f} : Vec3{0.72f, 0.66f, 0.56f};
    const Vec3 roof{0.22f, 0.23f, 0.27f};
    const float half = s * 0.5f, wallH = 6.f;
    // curtain wall with masonry skins (reuses the city-wall builder on a small square, one gate +z)
    const int grid = 3;
    const MeshData ring = makeCityWall(era, half - 1.f, grid, (2.f * half - 2.f) / grid, {1 + grid * (grid - 1)}, seed ^ 0xCA57u, 999.f);
    lm.walls.vertices.insert(lm.walls.vertices.end(), ring.vertices.begin(), ring.vertices.end());
    for (std::uint32_t i : ring.indices) lm.walls.indices.push_back(i);
    // corner towers: round with conical roofs (medieval) / square (antique)
    for (int a = -1; a <= 1; a += 2)
        for (int b = -1; b <= 1; b += 2) {
            const float x = a * half, z = b * half, th = wallH + 4.f;
            if (medieval) {
                appendCylinder(lm.walls, x, z, 0.f, th, 2.2f, 16, stone * 0.95f);
                cone(lm.roof, x, z, th, 3.5f, 2.6f, roof);
            } else {
                box(lm.walls, {2.f, th * 0.5f, 2.f}, {x, th * 0.5f, z}, stone * 0.95f);
                hipRoof(lm.roof, x - 2.2f, x + 2.2f, z - 2.2f, z + 2.2f, th, 1.2f, Vec3{0.60f, 0.32f, 0.21f});
            }
        }
    // keep (Bergfried) + palas
    const float kh = medieval ? 22.f : 12.f, kw = 3.6f;
    const float keepRoomH = 6.f; // ground hall of the keep, solid above
    hollowRoom(lm, -half * 0.35f - kw, -half * 0.35f + kw, -half * 0.3f - kw, -half * 0.3f + kw, 0.f, keepRoomH, 1.0f, stone,
               stone * 0.6f, keepRoomH, {{0, -half * 0.35f, 2.0f, 3.0f}});
    box(lm.walls, {kw, (kh - keepRoomH) * 0.5f, kw}, {-half * 0.35f, keepRoomH + (kh - keepRoomH) * 0.5f, -half * 0.3f}, stone);
    for (int a = -1; a <= 1; a += 2)
        for (int b = -1; b <= 1; b += 2)
            for (int k = -1; k <= 1; ++k)
                box(lm.walls, {0.35f, 0.5f, 0.35f}, {-half * 0.35f + a * (kw - 0.35f) + (b == 1 ? k * 1.1f : 0.f), kh + 0.5f,
                                                     -half * 0.3f + b * (kw - 0.35f)}, stone * 0.95f);
    for (int f = 1; f <= 4; ++f)
        box(lm.details, {0.06f, 0.5f, 0.25f}, {-half * 0.35f + kw + 0.02f, kh * f / 5.f, -half * 0.3f}, Vec3{0.05f, 0.05f, 0.06f});
    const float ph = 8.f;
    hollowRoom(lm, half * 0.3f - half * 0.4f, half * 0.3f + half * 0.4f, -half * 0.45f - 3.f, -half * 0.45f + 3.f, 0.f, ph, 0.6f,
               stone * 1.04f, stone * 0.6f, ph, {{0, half * 0.3f, 2.4f, 3.4f}});
    gable(lm.roof, half * 0.3f - half * 0.4f - 0.3f, half * 0.3f + half * 0.4f + 0.3f, -half * 0.45f - 3.3f, -half * 0.45f + 3.3f, ph,
          3.5f, false, roof);
    windowRow(lm.details, half * 0.3f - half * 0.4f, half * 0.3f + half * 0.4f, -half * 0.45f + 3.03f, 5.f, 0.5f, 1.2f, 5,
              Vec3{0.20f, 0.24f, 0.34f}, stone * 1.1f, medieval);
    // gatehouse over the gate + wooden gate
    box(lm.walls, {2.6f, (wallH + 3.f) * 0.5f, 2.f}, {-3.2f, (wallH + 3.f) * 0.5f, half}, stone);
    box(lm.walls, {2.6f, (wallH + 3.f) * 0.5f, 2.f}, {3.2f, (wallH + 3.f) * 0.5f, half}, stone);
    box(lm.walls, {5.8f, 1.2f, 2.f}, {0.f, wallH + 1.8f, half}, stone);
    lm.height = kh + 1.f;
    return lm;
}

LandmarkMesh makeEraLandmark(Era era, float lotSize, unsigned seed) {
    if (era == Era::Medieval) return makeChurch(lotSize, seed);
    if (era == Era::Antique) return makeTemple(lotSize, seed);
    return {};
}

std::vector<CivicKind> eraCivicBuildings(Era era) {
    switch (era) {
        case Era::Medieval: return {CivicKind::Church, CivicKind::MarketHall, CivicKind::Manor, CivicKind::Manor};
        case Era::Antique: return {CivicKind::Temple, CivicKind::MarketHall, CivicKind::Manor, CivicKind::Temple};
        case Era::Modern: default: return {CivicKind::School, CivicKind::MarketHall, CivicKind::Church};
    }
}

LandmarkMesh makeCivicBuilding(CivicKind kind, Era era, float lotSize, unsigned seed) {
    switch (kind) {
        case CivicKind::Church: return makeChurch(lotSize, seed);
        case CivicKind::Temple: return makeTemple(lotSize, seed);
        case CivicKind::Manor: return makeManor(era, lotSize, seed);
        case CivicKind::MarketHall: return makeMarketHall(era, lotSize, seed);
        case CivicKind::School: return makeSchool(lotSize, seed);
        case CivicKind::Castle: return makeCastle(era, lotSize, seed);
    }
    return {};
}

const char* civicKindName(CivicKind k) {
    switch (k) {
        case CivicKind::Church: return "church";
        case CivicKind::Temple: return "temple";
        case CivicKind::Manor: return "manor";
        case CivicKind::MarketHall: return "market_hall";
        case CivicKind::School: return "school";
        case CivicKind::Castle: return "castle";
    }
    return "?";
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
    const Vec3 mortar = stone * 0.55f;
    unsigned k = 0;
    for (int side = 0; side < 4; ++side) {
        const bool alongZ = side < 2;
        const Vec3 u = alongZ ? Vec3{0.f, 0.f, 1.f} : Vec3{1.f, 0.f, 0.f};
        const Vec3 nOut = side == 0 ? Vec3{1.f, 0.f, 0.f} : side == 1 ? Vec3{-1.f, 0.f, 0.f}
                        : side == 2 ? Vec3{0.f, 0.f, 1.f} : Vec3{0.f, 0.f, -1.f};
        // wall runs between gaps: [a, b] intervals along the side
        std::vector<std::pair<float, float>> runs;
        {
            float a = -he;
            std::vector<std::pair<float, float>> gs;
            for (const Gap& g : gaps)
                if (g.side == side) gs.push_back({g.c - gapHalf, g.c + gapHalf});
            std::sort(gs.begin(), gs.end());
            for (const auto& g : gs) {
                if (g.first > a) runs.push_back({a, g.first});
                a = std::max(a, g.second);
            }
            if (a < he) runs.push_back({a, he});
        }
        for (const auto& r : runs) {
            const float len = r.second - r.first;
            if (len < 0.2f) continue;
            const Vec3 mid = sidePoint(side, 0.5f * (r.first + r.second), 0.f);
            // mortar core (slightly thinner than the masonry skin)
            const Vec3 half = alongZ ? Vec3{thick * 0.5f - 0.08f, wallH * 0.5f, len * 0.5f}
                                     : Vec3{len * 0.5f, wallH * 0.5f, thick * 0.5f - 0.08f};
            box(md, half, {mid.x, wallH * 0.5f, mid.z}, mortar);
            // stone skins on the outer + inner face
            for (int face = -1; face <= 1; face += 2) {
                const Vec3 n = nOut * static_cast<float>(face);
                const Vec3 o = sidePoint(side, r.first, 0.f) + n * (thick * 0.5f - 0.09f);
                // inner face runs the other way round so its stones face inwards correctly
                masonryFace(md, face > 0 ? o : o + u * len, face > 0 ? u : u * -1.f, n, len, wallH, stone,
                            seed ^ (static_cast<unsigned>(side * 2 + (face > 0)) * 0x9E37u) ^ ++k,
                            medieval ? 0.05f : 0.025f);
            }
            // wall walk cap + parapet: merlons (medieval) / continuous parapet (antique)
            box(md, alongZ ? Vec3{thick * 0.5f, 0.06f, len * 0.5f} : Vec3{len * 0.5f, 0.06f, thick * 0.5f},
                {mid.x, wallH + 0.06f, mid.z}, stone * 0.9f);
            for (float t = r.first + 0.6f; t < r.second - 0.3f; t += medieval ? 1.6f : 2.f) {
                const Vec3 po = sidePoint(side, t, thick * 0.35f);
                const float var = 0.85f + 0.25f * hash01(seed, ++k);
                if (medieval) {
                    const float mh = 0.45f + 0.08f * hash01(seed, ++k); // slightly uneven merlons
                    const Vec3 m = alongZ ? Vec3{0.24f, mh, 0.42f} : Vec3{0.42f, mh, 0.24f};
                    box(md, m, {po.x, wallH + 0.12f + mh, po.z}, stone * var);
                } else {
                    const Vec3 ph = alongZ ? Vec3{0.2f, 0.35f, 1.f} : Vec3{1.f, 0.35f, 0.2f};
                    box(md, ph, {po.x, wallH + 0.47f, po.z}, stone * var);
                }
            }
        }
        // towers: corners + spacing + both sides of every gate; masonry on all four faces
        std::vector<float> towersAt;
        const int nt = std::max(1, static_cast<int>(std::round(2.f * he / towerSpacing)));
        for (int i = 0; i <= nt; ++i) towersAt.push_back(-he + 2.f * he * static_cast<float>(i) / nt);
        for (const Gap& g : gaps)
            if (g.side == side) {
                towersAt.push_back(g.c - gapHalf - towerW * 0.4f);
                towersAt.push_back(g.c + gapHalf + towerW * 0.4f);
            }
        for (float t : towersAt) {
            if (inGap(side, t)) continue;
            const Vec3 c = sidePoint(side, t, 0.2f);
            const float th = towerH + 0.4f * hash01(seed, ++k);
            box(md, {towerW * 0.5f - 0.08f, th * 0.5f, towerW * 0.5f - 0.08f}, {c.x, th * 0.5f, c.z}, mortar);
            const Vec3 dirs[4] = {{1.f, 0.f, 0.f}, {-1.f, 0.f, 0.f}, {0.f, 0.f, 1.f}, {0.f, 0.f, -1.f}};
            for (int f = 0; f < 4; ++f) {
                const Vec3 n = dirs[f];
                const Vec3 uu{n.z, 0.f, -n.x}; // tangent (right-handed around the tower)
                const Vec3 o = Vec3{c.x, 0.f, c.z} + n * (towerW * 0.5f - 0.09f) - uu * (towerW * 0.5f);
                masonryFace(md, o, uu, n, towerW, th, stone * 0.96f, seed ^ (++k * 0x51EDu), medieval ? 0.05f : 0.025f);
            }
            box(md, {towerW * 0.5f, 0.07f, towerW * 0.5f}, {c.x, th + 0.07f, c.z}, stone * 0.9f);
            if (medieval) {
                for (int a = -1; a <= 1; a += 2)
                    for (int b = -1; b <= 1; b += 2)
                        box(md, {0.35f, 0.5f, 0.35f}, {c.x + a * (towerW * 0.5f - 0.35f), th + 0.64f,
                                                       c.z + b * (towerW * 0.5f - 0.35f)}, stone * (0.85f + 0.2f * hash01(seed, ++k)));
            }
        }
    }
    return md;
}

} // namespace fuhglgraphics::procedural
