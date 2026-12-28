// Procedural street / path material textures: seamlessly tiling albedo / height / normal sets
// on the CPU (same bake path as the building materials). Every pattern is built from integer
// counts per tile and periodic hash noise, so the tile wraps without seams; heights follow the
// POM convention of render/parallax.hpp (1 = surface, 0 = deepest). Albedo texels are authored
// in sRGB (upload as GL_SRGB8_ALPHA8, like the facade sets).

#include <fuhglgraphics/procedural/street_materials.hpp>

#include "material_bake_internal.hpp"

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::procedural {

using fuhgl::math::Vec3;

const char* streetSurfaceName(StreetSurface s) {
    switch (s) {
        case StreetSurface::Asphalt: return "asphalt";
        case StreetSurface::Cobblestone: return "cobblestone";
        case StreetSurface::ConcreteSlabs: return "concrete_slabs";
        case StreetSurface::BlockPavers: return "block_pavers";
        case StreetSurface::Gravel: return "gravel";
        case StreetSurface::GraniteCurb: return "granite_curb";
        case StreetSurface::Fieldstones: return "fieldstones";
        case StreetSurface::OldFieldstones: return "old_fieldstones";
        case StreetSurface::TroddenEarth: return "trodden_earth";
        default: return nullptr;
    }
}

fuhgl::math::Vec2 streetTileMeters(StreetSurface s) {
    switch (s) {
        case StreetSurface::Asphalt: return {2.0f, 2.0f};
        case StreetSurface::Cobblestone: return {1.6f, 1.6f};   // 2 arcs of 80 cm, 16 courses of 10 cm
        case StreetSurface::ConcreteSlabs: return {1.2f, 1.2f}; // 4 x 4 slabs of 30 cm
        case StreetSurface::BlockPavers: return {0.8f, 0.8f};   // 4 x 8 pavers of 20 x 10 cm
        case StreetSurface::Gravel: return {1.0f, 1.0f};
        case StreetSurface::GraniteCurb: return {1.0f, 0.5f};   // one 1 m curb block per tile
        case StreetSurface::Fieldstones: return {3.0f, 3.0f};   // 8 courses of about 37 cm
        case StreetSurface::OldFieldstones: return {3.0f, 3.0f};
        case StreetSurface::TroddenEarth: return {2.5f, 2.5f};
        default: return {1.f, 1.f};
    }
}

namespace {

using namespace matbake;

Vec3 mixc(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }

// --- asphalt ----------------------------------------------------------------------------------
Texel asphalt(float u, float v, unsigned seed) {
    const float grain = pfbm(u, v, 128, 2, 101u + seed);
    // aggregate: one chip per cell of a 96 x 96 lattice, a third of them exposed
    const int ax = static_cast<int>(u * 96.f), ay = static_cast<int>(v * 96.f);
    const float fx = u * 96.f - ax - 0.5f, fy = v * 96.f - ay - 0.5f;
    const float chipR = 0.25f + 0.2f * hashf(ax, ay, 102u + seed);
    const float chip = hashf(ax, ay, 103u + seed) > 0.62f ? smooth(chipR, chipR * 0.4f, std::sqrt(fx * fx + fy * fy)) : 0.f;
    const float chipTone = hashf(ax, ay, 104u + seed);
    // wear / patches: newer, darker asphalt with a slight step at the edge
    const float patchN = pfbm(u, v, 2, 3, 105u + seed);
    const float patch = smooth(0.60f, 0.63f, patchN);
    // cracks: ridges of a periodic fBm, sealed (wide, glossy black, slightly raised) in places
    const float ridge = std::fabs(pfbm(u, v, 4, 4, 106u + seed) - 0.5f);
    const float crack = (1.f - smooth(0.004f, 0.012f, ridge)) * (1.f - patch);
    const float sealMask = smooth(0.55f, 0.6f, pnoise(u, v, 3, 107u + seed));
    const float seal = (1.f - smooth(0.018f, 0.026f, ridge)) * sealMask * (1.f - patch);
    Texel t;
    Vec3 base = Vec3{0.30f, 0.30f, 0.31f} * (0.85f + 0.3f * grain);
    base = mixc(base, Vec3{0.24f, 0.24f, 0.25f} * (0.9f + 0.2f * grain), patch);
    const Vec3 chipC = mixc(Vec3{0.42f, 0.41f, 0.40f}, Vec3{0.55f, 0.52f, 0.48f}, chipTone);
    t.c = mixc(base, chipC, chip * 0.8f * (1.f - patch * 0.6f));
    t.h = 0.78f + 0.12f * grain + 0.08f * chip - 0.03f * patch;
    t.c = mixc(t.c, Vec3{0.13f, 0.13f, 0.14f}, seal);
    t.h = t.h + (0.92f - t.h) * seal;
    t.c = mixc(t.c, Vec3{0.08f, 0.08f, 0.08f}, crack);
    t.h = t.h * (1.f - 0.75f * crack);
    return t;
}

// --- granite setts in segmental arcs (Segmentbogenpflaster) ---------------------------------
Texel cobble(float u, float v, unsigned seed) {
    const int arcs = 2, rows = 16, perArc = 8;
    const float au = u * arcs;
    const int ai = static_cast<int>(std::floor(au));
    const float af = au - ai; // 0..1 across one arc
    const float bow = 0.55f * (1.f - (2.f * af - 1.f) * (2.f * af - 1.f)); // arc height in rows
    const float y = v * rows + bow;
    const int cy = static_cast<int>(std::floor(y));
    const int ry = ((cy % rows) + rows) % rows;
    const float x = af * perArc + hashf(ry, ai, 201u + seed) * 0.9f;
    const int cx = static_cast<int>(std::floor(x));
    const int rx = ((cx % perArc) + perArc) % perArc + ai * perArc;
    Cell c{rx, ry, x - std::floor(x), y - std::floor(y)};
    // stones are not square: jitter the joint widths per stone
    const float jw = 0.05f + 0.05f * hashf(rx, ry, 202u + seed);
    const float face = blockProfile(c, jw, 0.06f, 0.22f);
    const float dx = c.fx - 0.5f, dy = c.fy - 0.5f;
    const float dome = 1.f - 0.9f * (dx * dx + dy * dy);
    const float tone = hashf(rx, ry, 203u + seed);
    const float kind = hashf(rx, ry, 204u + seed);
    Vec3 stoneC = mixc(Vec3{0.46f, 0.46f, 0.47f}, Vec3{0.62f, 0.61f, 0.60f}, tone);       // grey granite
    if (kind > 0.78f) stoneC = mixc(Vec3{0.55f, 0.45f, 0.42f}, Vec3{0.66f, 0.55f, 0.50f}, tone); // reddish
    else if (kind < 0.15f) stoneC = mixc(Vec3{0.36f, 0.38f, 0.42f}, Vec3{0.46f, 0.48f, 0.52f}, tone); // bluish
    const float speck = hashf(static_cast<int>(u * 512.f), static_cast<int>(v * 512.f), 205u + seed);
    stoneC = stoneC * (0.85f + 0.25f * speck) * (0.92f + 0.12f * pfbm(u, v, 32, 2, 206u + seed));
    // polished tops (traffic) are a little lighter
    stoneC = stoneC * (1.f + 0.08f * dome);
    const Vec3 sand = Vec3{0.30f, 0.27f, 0.22f} * (0.8f + 0.3f * pfbm(u, v, 64, 2, 207u + seed));
    Texel t;
    t.c = mixc(sand, stoneC, face);
    t.h = 0.08f + 0.92f * face * (0.7f + 0.3f * dome);
    return t;
}

// --- sidewalk slabs (Gehwegplatten 30 x 30 cm) ------------------------------------------------
Texel slabs(float u, float v, unsigned seed) {
    const Cell c = bond(u, v, 4, 4, 0.f);
    const float face = blockProfile(c, 0.012f, 0.012f, 0.03f);
    const float tone = hashf(c.cx, c.cy, 301u + seed);
    const float grain = pfbm(u, v, 96, 2, 302u + seed);
    const float stain = pfbm(u, v, 3, 3, 303u + seed);
    Vec3 slab = mixc(Vec3{0.56f, 0.55f, 0.53f}, Vec3{0.66f, 0.65f, 0.62f}, tone) * (0.88f + 0.2f * grain);
    slab = slab * (0.85f + 0.2f * smooth(0.3f, 0.7f, stain));
    // a few cracked slabs (a diagonal crack through the slab)
    float crack = 0.f;
    if (hashf(c.cx, c.cy, 304u + seed) < 0.14f) {
        const float k = 0.3f + 0.5f * hashf(c.cx, c.cy, 305u + seed);
        const float d = std::fabs(c.fy - (k + (0.6f - k) * c.fx) + 0.03f * (pnoise(u, v, 48, 306u + seed) - 0.5f));
        crack = 1.f - smooth(0.004f, 0.012f, d);
    }
    // joints: dark sand with moss / weeds
    const float moss = smooth(0.45f, 0.65f, pfbm(u, v, 8, 3, 307u + seed));
    const Vec3 joint = mixc(Vec3{0.25f, 0.23f, 0.20f}, Vec3{0.20f, 0.28f, 0.10f}, moss);
    Texel t;
    t.c = mixc(joint, slab, face);
    t.c = mixc(t.c, Vec3{0.18f, 0.18f, 0.18f}, crack);
    t.h = (0.15f + 0.85f * face) * (0.96f + 0.04f * grain) * (1.f - 0.6f * crack);
    return t;
}

// --- block pavers (Rechteckpflaster 20 x 10 cm, running bond) --------------------------------
Texel pavers(float u, float v, unsigned seed) {
    const Cell c = bond(u, v, 4, 8);
    const float face = blockProfile(c, 0.02f, 0.04f, 0.07f);
    const float tone = hashf(c.cx, c.cy, 401u + seed);
    const float grain = pfbm(u, v, 64, 2, 402u + seed);
    Vec3 p = mixc(Vec3{0.50f, 0.49f, 0.48f}, Vec3{0.62f, 0.61f, 0.59f}, tone);
    if (hashf(c.cx, c.cy, 403u + seed) < 0.18f) p = Vec3{0.38f, 0.38f, 0.39f}; // anthracite accents
    p = p * (0.88f + 0.22f * grain);
    const Vec3 joint{0.30f, 0.28f, 0.24f};
    Texel t;
    t.c = mixc(joint, p, face);
    t.h = 0.1f + 0.9f * face * (0.95f + 0.05f * grain);
    return t;
}

// --- gravel (Worley pebbles on a periodic jittered lattice) ----------------------------------
Texel gravel(float u, float v, unsigned seed) {
    const int n = 28;
    const float x = u * n, y = v * n;
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    float best = 1e9f, r = 0.4f;
    int bx = 0, by = 0;
    for (int oy = -1; oy <= 1; ++oy)
        for (int ox = -1; ox <= 1; ++ox) {
            const int cx = ix + ox, cy = iy + oy;
            const int wx = ((cx % n) + n) % n, wy = ((cy % n) + n) % n;
            const float px = cx + 0.2f + 0.6f * hashf(wx, wy, 501u + seed);
            const float py = cy + 0.2f + 0.6f * hashf(wx, wy, 502u + seed);
            const float rr = 0.38f + 0.25f * hashf(wx, wy, 503u + seed);
            const float d = std::hypot(x - px, y - py) / rr;
            if (d < best) { best = d; bx = wx; by = wy; r = rr; }
        }
    (void)r;
    const float dome = best < 1.f ? std::sqrt(1.f - best * best) : 0.f;
    const float tone = hashf(bx, by, 504u + seed), kind = hashf(bx, by, 505u + seed);
    Vec3 pc = mixc(Vec3{0.55f, 0.52f, 0.47f}, Vec3{0.72f, 0.68f, 0.60f}, tone);
    if (kind > 0.7f) pc = mixc(Vec3{0.42f, 0.42f, 0.43f}, Vec3{0.58f, 0.58f, 0.58f}, tone);
    else if (kind < 0.2f) pc = mixc(Vec3{0.50f, 0.40f, 0.30f}, Vec3{0.62f, 0.50f, 0.38f}, tone);
    const Vec3 fines = Vec3{0.40f, 0.37f, 0.32f} * (0.85f + 0.3f * pfbm(u, v, 64, 2, 506u + seed));
    Texel t;
    t.c = mixc(fines, pc * (0.85f + 0.25f * dome), smooth(0.f, 0.25f, dome));
    t.h = 0.15f + 0.85f * dome;
    return t;
}

// --- granite curb face -----------------------------------------------------------------------
Texel curb(float u, float v, unsigned seed) {
    Cell c{0, 0, u, v};
    const float face = blockProfile(c, 0.006f, 0.f, 0.02f);
    const float pick = pfbm(u, v, 96, 3, 601u + seed);
    const float speck = hashf(static_cast<int>(u * 384.f), static_cast<int>(v * 192.f), 602u + seed);
    Vec3 g = Vec3{0.58f, 0.58f, 0.57f} * (0.85f + 0.2f * pick);
    if (speck > 0.9f) g = Vec3{0.25f, 0.25f, 0.26f};
    else if (speck < 0.07f) g = Vec3{0.78f, 0.77f, 0.75f};
    // tyre scuffs along the top edge
    g = g * (1.f - 0.25f * smooth(0.7f, 1.f, v) * pnoise(u, v, 6, 603u + seed));
    Texel t;
    t.c = mixc(Vec3{0.2f, 0.2f, 0.2f}, g, face);
    t.h = (0.2f + 0.8f * face) * (0.9f + 0.1f * pick);
    return t;
}

// --- medieval paving: hand-cut stones in wavy courses -----------------------------------------
Texel fieldstones(float u, float v, unsigned seed, bool old = false) {
    const int rows = 8, columns = 7;
    // wavy courses and crooked joints: bend the lattice with periodic noise
    const float y = v * rows + 0.7f * (pnoise(u, v, 4, 701u + seed) - 0.5f) + 0.25f * (pnoise(u, v, 14, 702u + seed) - 0.5f);
    const int cy = static_cast<int>(std::floor(y)), ry = ((cy % rows) + rows) % rows;
    const float x = u * columns + hashf(ry, 0, 703u + seed) + 0.3f * (pnoise(u, v, 12, 704u + seed) - 0.5f);
    // joints move per stone, so widths differ
    const auto joint = [&](int i) { return i + 0.5f * (hashf(((i % columns) + columns) % columns, ry, 705u + seed) - 0.5f); };
    int cx = static_cast<int>(std::floor(x));
    if (x < joint(cx)) --cx;
    else if (x >= joint(cx + 1)) ++cx;
    const int rx = ((cx % columns) + columns) % columns;
    const float left = joint(cx), width = joint(cx + 1) - left;
    // distance to the nearest joint in courses, with rounded corners
    const float dx = std::min(x - left, left + width - x) * (static_cast<float>(rows) / columns), dy = std::min(y - cy, cy + 1.f - y);
    const float r = 0.2f, qx = std::max(0.f, r - dx), qy = std::max(0.f, r - dy);
    const float inside = std::min({dx, dy, r - std::sqrt(qx * qx + qy * qy)});
    const float face = smooth(0.035f, 0.085f, inside), dome = smooth(0.05f, 0.4f, inside);
    const float tone = hashf(rx, ry, 706u + seed), kind = hashf(rx, ry, 707u + seed);
    Vec3 c = mixc(Vec3{0.60f, 0.58f, 0.52f}, Vec3{0.80f, 0.78f, 0.71f}, tone);
    if (kind > 0.85f) c = mixc(Vec3{0.62f, 0.54f, 0.43f}, Vec3{0.74f, 0.65f, 0.53f}, tone);
    else if (kind < 0.15f) c = mixc(Vec3{0.50f, 0.52f, 0.53f}, Vec3{0.62f, 0.64f, 0.64f}, tone);
    c = c * (0.9f + 0.12f * pfbm(u, v, 24, 3, 708u + seed)) * (0.94f + 0.08f * dome);
    const float moss = smooth(0.5f, 0.66f, pfbm(u, v, 5, 3, 709u + seed));
    const Vec3 gap = mixc(Vec3{0.24f, 0.21f, 0.17f}, Vec3{0.23f, 0.29f, 0.12f}, moss);
    Texel t;
    t.c = mixc(gap, c, face);
    t.h = 0.08f + 0.92f * face * (0.75f + 0.25f * dome);
    if (old) {
        // sunk by its own amount, leaning its own way, with a chipped rim and a rough face
        const float across = (x - left) / std::max(width, 0.1f) - 0.5f, along = y - cy - 0.5f;
        const float sunk = 0.42f * hashf(rx, ry, 711u + seed) * hashf(rx, ry, 712u + seed);
        const float lean = 0.34f * ((hashf(rx, ry, 713u + seed) - 0.5f) * across + (hashf(rx, ry, 714u + seed) - 0.5f) * along) * 2.f;
        const float rough = pfbm(u, v, 40, 3, 715u + seed) - 0.5f, chips = smooth(0.62f, 0.72f, pfbm(u, v, 22, 2, 716u + seed)) * (1.f - dome);
        t.h = 0.05f + face * sat(0.66f + 0.29f * dome - sunk + lean + 0.16f * rough - 0.22f * chips);
        t.c = t.c * (0.80f + 0.24f * smooth(0.1f, 0.75f, t.h)) * (1.f + 0.25f * rough);
    }
    return t;
}

// --- a road of bare earth ----------------------------------------------------------------------
Texel earth(float u, float v, unsigned seed) {
    float h = 0.40f + 0.34f * pfbm(u, v, 5, 4, 801u + seed) + 0.16f * (pfbm(u, v, 26, 3, 802u + seed) - 0.5f);
    Vec3 c = mixc(Vec3{0.40f, 0.30f, 0.20f}, Vec3{0.56f, 0.45f, 0.31f}, pfbm(u, v, 4, 3, 803u + seed)) * (0.82f + 0.36f * pfbm(u, v, 48, 2, 804u + seed));
    // hoof prints: a horseshoe pressed into the ground, its rim pushed up
    const int n = 5;
    const float x = u * n, y = v * n;
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    for (int oy = -1; oy <= 1; ++oy)
        for (int ox = -1; ox <= 1; ++ox) {
            const int wx = ((ix + ox) % n + n) % n, wy = ((iy + oy) % n + n) % n;
            if (hashf(wx, wy, 805u + seed) < 0.45f) continue;
            const float dx = x - (ix + ox + 0.25f + 0.5f * hashf(wx, wy, 806u + seed)), dy = y - (iy + oy + 0.25f + 0.5f * hashf(wx, wy, 807u + seed));
            const float a = 6.2831853f * hashf(wx, wy, 808u + seed), px = dx * std::cos(a) + dy * std::sin(a), py = dy * std::cos(a) - dx * std::sin(a);
            const float r = std::hypot(px, py * 0.85f), open = py < -0.02f && std::fabs(px) < 0.07f ? 0.f : 1.f;
            const float iron = (1.f - smooth(0.022f, 0.05f, std::fabs(r - 0.13f))) * open, sole = 1.f - smooth(0.09f, 0.14f, r), rim = 1.f - smooth(0.f, 0.04f, std::fabs(r - 0.215f));
            h += -0.26f * iron - 0.10f * sole + 0.09f * rim;
            c = c * (1.f - 0.25f * iron - 0.10f * sole);
        }
    // pebbles, half buried
    const int m = 17;
    const float gx = u * m, gy = v * m;
    const int jx = static_cast<int>(std::floor(gx)), jy = static_cast<int>(std::floor(gy));
    for (int oy = -1; oy <= 1; ++oy)
        for (int ox = -1; ox <= 1; ++ox) {
            const int wx = ((jx + ox) % m + m) % m, wy = ((jy + oy) % m + m) % m;
            if (hashf(wx, wy, 809u + seed) < 0.66f) continue;
            const float r = 0.14f + 0.26f * hashf(wx, wy, 810u + seed) * hashf(wx, wy, 813u + seed);
            const float dx = gx - (jx + ox + 0.3f + 0.4f * hashf(wx, wy, 811u + seed)), dy = gy - (jy + oy + 0.3f + 0.4f * hashf(wx, wy, 812u + seed));
            const float d = std::hypot(dx, dy * 1.25f) / r;
            if (d >= 1.f) continue;
            const float dome = std::sqrt(1.f - d * d);
            h = std::max(h, 0.42f + 0.55f * dome);
            c = mixc(c, mixc(Vec3{0.46f, 0.45f, 0.42f}, Vec3{0.68f, 0.64f, 0.56f}, hashf(wx, wy, 814u + seed)), smooth(0.f, 0.3f, dome));
        }
    Texel t;
    t.h = sat(h);
    t.c = c * (0.78f + 0.28f * smooth(0.15f, 0.7f, t.h));
    return t;
}

} // namespace

MaterialTextureSet makeStreetTextures(StreetSurface s, int size, unsigned seed) {
    const fuhgl::math::Vec2 tile = streetTileMeters(s);
    switch (s) {
        case StreetSurface::Asphalt:
            return bake(size, tile, 0.004f, 0.8f, 6.f, [&](float u, float v) { return asphalt(u, v, seed); });
        case StreetSurface::Cobblestone:
            return bake(size, tile, 0.022f, 0.6f, 10.f, [&](float u, float v) { return cobble(u, v, seed); });
        case StreetSurface::ConcreteSlabs:
            return bake(size, tile, 0.008f, 0.85f, 6.f, [&](float u, float v) { return slabs(u, v, seed); });
        case StreetSurface::BlockPavers:
            return bake(size, tile, 0.014f, 0.8f, 7.f, [&](float u, float v) { return pavers(u, v, seed); });
        case StreetSurface::Gravel:
            return bake(size, tile, 0.02f, 0.9f, 8.f, [&](float u, float v) { return gravel(u, v, seed); });
        case StreetSurface::GraniteCurb:
            return bake(size, tile, 0.006f, 0.7f, 5.f, [&](float u, float v) { return curb(u, v, seed); });
        case StreetSurface::Fieldstones:
            return bake(size, tile, 0.03f, 0.75f, 9.f, [&](float u, float v) { return fieldstones(u, v, seed); });
        case StreetSurface::OldFieldstones:
            return bake(size, tile, 0.045f, 0.8f, 11.f, [&](float u, float v) { return fieldstones(u, v, seed, true); });
        case StreetSurface::TroddenEarth:
            return bake(size, tile, 0.04f, 0.92f, 12.f, [&](float u, float v) { return earth(u, v, seed); });
        default: break;
    }
    return bake(size, tile, 0.f, 0.8f, 1.f, [](float, float) { return Texel{}; });
}

} // namespace fuhglgraphics::procedural
