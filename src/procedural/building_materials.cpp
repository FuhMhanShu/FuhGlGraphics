// Procedural building material textures (facades + roofs): seamlessly tiling albedo / height /
// normal sets on the CPU. Every pattern is built from integer counts per tile and periodic
// hash noise, so the tile wraps without seams; heights follow the POM convention of
// render/parallax.hpp (1 = surface, 0 = deepest). Row 0 of each image is v = 0 (bottom of the
// wall / eave of the roof), u runs along the wall.

#include <fuhglgraphics/procedural/building_materials.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>

#include <fuhglgraphics/math/deterministic.hpp>

#include "material_bake_internal.hpp"

namespace dmath = fuhglgraphics::math::dmath; // P3: libm-free transcendentals

namespace fuhglgraphics::procedural {

fuhgl::math::Vec2 facadeTileMeters(FacadeMaterial m) {
    switch (m) {
        case FacadeMaterial::Brick: return {2.0f, 0.6f};    // 8 x 8 bricks of 25 x 7.5 cm
        case FacadeMaterial::Plaster: return {2.0f, 2.0f};
        case FacadeMaterial::Stone: return {2.4f, 1.8f};    // 6 x 6 ashlar blocks of 40 x 30 cm
        case FacadeMaterial::Wood: return {2.4f, 1.2f};     // 8 boards of 15 cm, 1.2 m planks
        case FacadeMaterial::Adobe: return {2.0f, 2.0f};
        case FacadeMaterial::Concrete: return {2.4f, 2.4f}; // 2 x 2 formwork panels of 1.2 m
    }
    return {2.f, 2.f};
}

fuhgl::math::Vec2 roofTileMeters(RoofMaterial m) {
    switch (m) {
        case RoofMaterial::ClayTiles: return {1.6f, 1.6f};    // 8 x 4 pantiles of 20 x 40 cm
        case RoofMaterial::Slate: return {1.6f, 1.6f};        // 8 x 8 slates of 20 x 20 cm
        case RoofMaterial::WoodShingles: return {1.6f, 1.6f}; // 8 courses of 20 cm
        case RoofMaterial::Thatch: return {2.0f, 2.0f};
        case RoofMaterial::Metal: return {2.4f, 2.4f};        // standing seams every 40 cm
        case RoofMaterial::Membrane: return {2.0f, 2.0f};
    }
    return {2.f, 2.f};
}

namespace {

using namespace matbake;

// --- facades ---------------------------------------------------------------------------------

Texel brick(float u, float v) {
    const Cell c = bond(u, v, 8, 8);
    // mortar joints ~1 cm on 25 x 7.5 cm bricks
    const float face = blockProfile(c, 0.035f, 0.11f, 0.05f);
    const float tone = hashf(c.cx, c.cy, 11u);
    const float grain = pfbm(u, v, 32, 3, 12u);
    const fuhgl::math::Vec3 a{0.56f, 0.24f, 0.16f}, b{0.72f, 0.38f, 0.24f}, burnt{0.38f, 0.17f, 0.12f};
    fuhgl::math::Vec3 col = a + (b - a) * tone;
    if (hashf(c.cx, c.cy, 13u) < 0.12f) col = burnt + (a - burnt) * tone; // klinker / burnt bricks
    col = col * (0.88f + 0.22f * grain);
    const fuhgl::math::Vec3 mortar = fuhgl::math::Vec3{0.70f, 0.67f, 0.61f} * (0.9f + 0.15f * grain);
    Texel t;
    t.c = mortar + (col - mortar) * face;
    t.h = 0.25f + 0.75f * face - (1.f - grain) * 0.08f * face;
    return t;
}

Texel plaster(float u, float v) {
    // Rauhputz: coarse grain + soft trowel swirls; vertex color = paint color (neutral texture)
    const float grain = pfbm(u, v, 64, 3, 21u), swirl = pfbm(u, v, 6, 3, 22u);
    const float pits = hashf(static_cast<int>(u * 256.f), static_cast<int>(v * 256.f), 23u) > 0.93f ? 1.f : 0.f;
    Texel t;
    const float l = 0.86f + 0.10f * swirl + 0.06f * grain - pits * 0.08f;
    t.c = {l, l * 0.985f, l * 0.95f};
    t.h = 0.75f + 0.2f * grain + 0.05f * swirl - pits * 0.3f;
    return t;
}

Texel stone(float u, float v) {
    // ashlar (Naturstein): irregular block lengths per course, chiselled faces, deep joints
    const int rows = 6;
    const float y = v * rows;
    const int cy = static_cast<int>(std::floor(y));
    const int ry = ((cy % rows) + rows) % rows;
    // 3..5 blocks per course with jittered joints (positions wrap per tile)
    const int nb = 3 + static_cast<int>(hashf(ry, 0, 31u) * 3.f);
    float x = u * nb + hashf(ry, 1, 32u);
    const int cx = static_cast<int>(std::floor(x));
    Cell c{((cx % nb) + nb) % nb, ry, x - std::floor(x), y - std::floor(y)};
    const float face = blockProfile(c, 0.025f, 0.04f, 0.09f);
    const float tone = hashf(c.cx + ry * 7, ry, 33u);
    const float chisel = pfbm(u, v, 24, 3, 34u);
    fuhgl::math::Vec3 col = fuhgl::math::Vec3{0.58f, 0.56f, 0.52f} * (0.78f + 0.32f * tone);
    col = col + fuhgl::math::Vec3{0.05f, 0.03f, 0.0f} * hashf(c.cx, ry, 35u); // warm sandstone hint
    col = col * (0.85f + 0.25f * chisel);
    const fuhgl::math::Vec3 mortar{0.46f, 0.44f, 0.41f};
    Texel t;
    t.c = mortar + (col - mortar) * face;
    t.h = 0.15f + 0.85f * face * (0.82f + 0.18f * chisel);
    return t;
}

Texel wood(float u, float v) {
    // horizontal boards (Stülpschalung) with grain, knots and staggered butt joints; every board
    // is thicker at its lower edge (it overlaps the board below) -> sawtooth height profile
    const int rows = 8;
    const float y = v * rows;
    const int cy = static_cast<int>(std::floor(y));
    const int ry = ((cy % rows) + rows) % rows;
    const float fy = y - std::floor(y);
    const float off = hashf(ry, 0, 41u);
    const float x = u * 2.f + off; // 1.2 m planks
    const int cx = static_cast<int>(std::floor(x));
    const float fx = x - std::floor(x);
    const int plank = ((cx % 2) + 2) % 2;
    const float tone = hashf(plank, ry, 42u);
    // grain: stretched noise along u + growth rings
    const float g = pfbm(u * 0.25f + tone, v * 4.f, 8, 4, 43u);
    const float rings = 0.5f + 0.5f * dmath::sin((v * rows * 6.f + g * 9.f + tone * 20.f) * 3.14159f);
    const fuhgl::math::Vec3 light{0.63f, 0.44f, 0.27f}, dark{0.40f, 0.26f, 0.15f};
    fuhgl::math::Vec3 col = dark + (light - dark) * (0.35f + 0.45f * tone + 0.2f * rings);
    // knots
    const float kx = hashf(plank, ry, 44u), ky = 0.5f;
    const float kd = dmath::hypot((fx - kx) * 4.f, (fy - ky) * 1.2f);
    if (hashf(plank, ry, 45u) < 0.35f) col = col * (0.55f + 0.45f * smooth(0.05f, 0.18f, kd));
    const float joint = smooth(0.0f, 0.012f, std::min(fx, 1.f - fx)); // butt joint
    const float gap = smooth(0.0f, 0.07f, fy);                       // shadow line under the board above
    Texel t;
    t.c = col * (0.55f + 0.45f * gap) * (0.6f + 0.4f * joint);
    t.h = (0.35f + 0.6f * (1.f - fy * 0.6f)) * gap * (0.5f + 0.5f * joint) + 0.04f * g;
    return t;
}

Texel adobe(float u, float v) {
    // Lehmputz: warm earth plaster, hand-smoothed undulation, straw fibres, fine cracks
    const float wave = pfbm(u, v, 4, 3, 51u), grain = pfbm(u, v, 48, 2, 52u);
    const float crackN = pfbm(u, v, 10, 3, 53u);
    const float crack = 1.f - smooth(0.0f, 0.012f, std::fabs(crackN - 0.5f));
    const float straw = hashf(static_cast<int>(u * 180.f), static_cast<int>(v * 600.f), 54u) > 0.985f ? 1.f : 0.f;
    Texel t;
    fuhgl::math::Vec3 col = fuhgl::math::Vec3{0.80f, 0.64f, 0.45f} * (0.88f + 0.12f * wave + 0.06f * grain);
    col = col + fuhgl::math::Vec3{0.12f, 0.10f, 0.02f} * straw;
    t.c = col * (1.f - 0.35f * crack);
    t.h = 0.7f + 0.22f * wave + 0.06f * grain - 0.4f * crack;
    return t;
}

Texel concrete(float u, float v) {
    // Sichtbeton: 2 x 2 formwork panels, panel joints, tie holes, subtle board marks
    const float pu = u * 2.f, pv = v * 2.f;
    const float fx = pu - std::floor(pu), fy = pv - std::floor(pv);
    const float joint = std::min(smooth(0.f, 0.012f, std::min(fx, 1.f - fx)), smooth(0.f, 0.012f, std::min(fy, 1.f - fy)));
    float hole = 1.f;
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j) {
            const float d = dmath::hypot(fx - (0.25f + 0.5f * i), fy - (0.25f + 0.5f * j));
            hole = std::min(hole, smooth(0.012f, 0.02f, d));
        }
    const float cloud = pfbm(u, v, 6, 4, 61u), pores = pfbm(u, v, 96, 1, 62u);
    Texel t;
    const float l = 0.66f + 0.12f * cloud - (pores > 0.8f ? 0.06f : 0.f);
    t.c = fuhgl::math::Vec3{l, l * 1.0f, l * 1.02f} * (0.8f + 0.2f * joint) * (0.7f + 0.3f * hole);
    t.h = (0.85f + 0.1f * cloud) * (0.6f + 0.4f * joint) * (0.5f + 0.5f * hole);
    return t;
}

// --- roofs (v = up the slope; each course overlaps the one below) ----------------------------

Texel clayTiles(float u, float v) {
    // pantiles (Hohlpfanne): 8 waves across, 4 courses; a course is thick at its lower edge and
    // tucks under the course above. Tone varies softly per tile (fired clay), with a few
    // darker replacement tiles and lichen in the troughs — no checkerboard.
    const int rows = 4;
    const float y = v * rows;
    const int cy = static_cast<int>(std::floor(y));
    const float fy = y - std::floor(y);
    const float x = u * 8.f + ((cy & 1) ? 0.08f : 0.f);
    const int cx = static_cast<int>(std::floor(x));
    const float fx = x - std::floor(x);
    const float wave = 0.5f - 0.5f * dmath::cos(fx * 6.28318f);            // 0 in the trough, 1 on the crest
    const float course = 1.f - fy * 0.45f;                               // thick lower edge
    const float lip = smooth(0.0f, 0.05f, fy);                           // shadow under the course above
    const int ry = ((cy % rows) + rows) % rows, rx = ((cx % 8) + 8) % 8;
    const float tone = hashf(rx, ry, 71u), grain = pfbm(u, v, 32, 2, 72u), cloud = pfbm(u, v, 3, 3, 74u);
    fuhgl::math::Vec3 col = fuhgl::math::Vec3{0.60f, 0.27f, 0.17f} * (0.9f + 0.12f * tone) *
                            (0.92f + 0.1f * grain) * (0.88f + 0.2f * cloud);
    if (hashf(rx, ry, 73u) < 0.06f) col = col * 0.8f; // replacement tiles
    const float lichen = smooth(0.55f, 0.8f, pfbm(u, v, 12, 2, 75u)) * (1.f - wave);
    col = col + (fuhgl::math::Vec3{0.42f, 0.42f, 0.30f} - col) * (0.35f * lichen);
    Texel t;
    t.c = col * (0.6f + 0.4f * lip) * (0.82f + 0.18f * wave);
    t.h = (0.2f + 0.5f * wave * course + 0.3f * course) * (0.3f + 0.7f * lip);
    return t;
}

Texel slate(float u, float v) {
    // Schiefer: staggered rectangular slates, dark blue-grey, slight chipped edges
    const Cell c = bond(u, v, 8, 8);
    const float chip = pfbm(u, v, 40, 2, 81u);
    const float edge = smooth(0.f, 0.04f + 0.03f * chip, std::min(c.fx, 1.f - c.fx));
    const float lip = smooth(0.f, 0.08f, c.fy);
    const float tone = hashf(c.cx, c.cy, 82u);
    Texel t;
    fuhgl::math::Vec3 col = fuhgl::math::Vec3{0.20f, 0.22f, 0.26f} * (0.8f + 0.4f * tone) * (0.9f + 0.2f * chip);
    t.c = col * (0.45f + 0.55f * std::min(edge, lip));
    t.h = (0.3f + 0.7f * (1.f - c.fy * 0.5f)) * edge * lip;
    return t;
}

Texel woodShingles(float u, float v) {
    // Holzschindeln: courses with random shingle widths, silver-weathered grain
    const int rows = 8;
    const float y = v * rows;
    const int cy = static_cast<int>(std::floor(y));
    const int ry = ((cy % rows) + rows) % rows;
    const float fy = y - std::floor(y);
    // 5..7 shingles per course with jittered edges
    const int nb = 5 + static_cast<int>(hashf(ry, 3, 91u) * 3.f);
    const float x = u * nb + hashf(ry, 4, 92u);
    const int cx = static_cast<int>(std::floor(x));
    const float fx = x - std::floor(x);
    const int sx = ((cx % nb) + nb) % nb;
    const float tone = hashf(sx, ry, 93u);
    const float g = pfbm(u * 0.3f + tone, v * 3.f, 10, 3, 94u);
    fuhgl::math::Vec3 col = fuhgl::math::Vec3{0.45f, 0.36f, 0.27f} * (0.7f + 0.45f * tone);
    col = col + (fuhgl::math::Vec3{0.52f, 0.52f, 0.50f} - col) * (0.25f * tone); // silver weathering
    col = col * (0.82f + 0.3f * g);
    const float gap = smooth(0.f, 0.03f, std::min(fx, 1.f - fx));
    const float lip = smooth(0.f, 0.09f, fy);
    Texel t;
    t.c = col * (0.5f + 0.5f * std::min(gap, lip));
    t.h = (0.3f + 0.65f * (1.f - fy * 0.7f) + 0.05f * g) * gap * lip;
    return t;
}

Texel thatch(float u, float v) {
    // Reet/Palmstroh: dense straw strands along the slope, layered bundles, sun-bleached tips
    const float strands = pfbm(u * 6.f, v * 0.5f, 16, 3, 101u);
    const float bundles = pfbm(u, v, 5, 2, 102u);
    const float y = v * 5.f;
    const float fy = y - std::floor(y);
    const float layer = smooth(0.f, 0.12f, fy);
    Texel t;
    fuhgl::math::Vec3 col = fuhgl::math::Vec3{0.62f, 0.52f, 0.33f} * (0.7f + 0.35f * strands) * (0.85f + 0.2f * bundles);
    col = col + fuhgl::math::Vec3{0.08f, 0.07f, 0.04f} * (1.f - fy); // bleached lower tips
    t.c = col * (0.6f + 0.4f * layer);
    t.h = (0.45f + 0.4f * strands + 0.15f * bundles) * (0.55f + 0.45f * layer);
    return t;
}

Texel metal(float u, float v) {
    // standing-seam metal (Stehfalz): 6 panels per tile, raised seams, slight oil-canning
    const float x = u * 6.f;
    const float fx = x - std::floor(x);
    const float seam = 1.f - smooth(0.0f, 0.035f, std::min(fx, 1.f - fx));
    const float canning = pfbm(u, v, 4, 2, 111u);
    const float patina = pfbm(u, v, 8, 3, 112u);
    Texel t;
    t.c = fuhgl::math::Vec3{0.46f, 0.50f, 0.52f} * (0.85f + 0.2f * patina) * (0.9f + 0.15f * seam);
    t.h = 0.55f + 0.4f * seam + 0.05f * canning;
    return t;
}

Texel membrane(float u, float v) {
    // flat roof: bitumen membrane with a gravel layer
    const float gravel = pfbm(u, v, 128, 1, 121u), stain = pfbm(u, v, 5, 3, 122u);
    Texel t;
    const float l = 0.38f + 0.22f * gravel;
    t.c = fuhgl::math::Vec3{l, l * 0.97f, l * 0.92f} * (0.85f + 0.2f * stain);
    t.h = 0.6f + 0.4f * gravel;
    return t;
}

} // namespace

MaterialTextureSet makeFacadeTextures(FacadeMaterial m, int size) {
    const fuhgl::math::Vec2 tile = facadeTileMeters(m);
    switch (m) {
        case FacadeMaterial::Brick: return bake(size, tile, 0.012f, 0.85f, 5.f, brick);
        case FacadeMaterial::Plaster: return bake(size, tile, 0.004f, 0.92f, 2.f, plaster);
        case FacadeMaterial::Stone: return bake(size, tile, 0.03f, 0.8f, 4.f, stone);
        case FacadeMaterial::Wood: return bake(size, tile, 0.012f, 0.7f, 5.f, wood);
        case FacadeMaterial::Adobe: return bake(size, tile, 0.006f, 0.95f, 2.f, adobe);
        case FacadeMaterial::Concrete: return bake(size, tile, 0.004f, 0.75f, 2.f, concrete);
    }
    return bake(size, tile, 0.004f, 0.9f, 2.f, plaster);
}

MaterialTextureSet makeRoofTextures(RoofMaterial m, int size) {
    const fuhgl::math::Vec2 tile = roofTileMeters(m);
    switch (m) {
        case RoofMaterial::ClayTiles: return bake(size, tile, 0.035f, 0.6f, 4.f, clayTiles);
        case RoofMaterial::Slate: return bake(size, tile, 0.015f, 0.45f, 4.f, slate);
        case RoofMaterial::WoodShingles: return bake(size, tile, 0.02f, 0.8f, 4.f, woodShingles);
        case RoofMaterial::Thatch: return bake(size, tile, 0.04f, 0.95f, 3.f, thatch);
        case RoofMaterial::Metal: return bake(size, tile, 0.01f, 0.35f, 3.f, metal);
        case RoofMaterial::Membrane: return bake(size, tile, 0.005f, 0.9f, 2.f, membrane);
    }
    return bake(size, tile, 0.01f, 0.8f, 2.f, membrane);
}

namespace {

fuhgl::math::Vec3 meanAlbedo(const MaterialTextureSet& t) {
    double r = 0, g = 0, b = 0;
    const std::size_t n = t.albedo.size() / 4;
    for (std::size_t i = 0; i < n; ++i) {
        r += t.albedo[i * 4];
        g += t.albedo[i * 4 + 1];
        b += t.albedo[i * 4 + 2];
    }
    if (n == 0) return {0.7f, 0.7f, 0.7f};
    const double k = 1.0 / (255.0 * static_cast<double>(n));
    return {static_cast<float>(r * k), static_cast<float>(g * k), static_cast<float>(b * k)};
}

} // namespace

fuhgl::math::Vec3 facadeAverageColor(FacadeMaterial m) {
    static const fuhgl::math::Vec3 cache[6] = {
        meanAlbedo(makeFacadeTextures(FacadeMaterial::Brick, 32)),    meanAlbedo(makeFacadeTextures(FacadeMaterial::Plaster, 32)),
        meanAlbedo(makeFacadeTextures(FacadeMaterial::Stone, 32)),    meanAlbedo(makeFacadeTextures(FacadeMaterial::Wood, 32)),
        meanAlbedo(makeFacadeTextures(FacadeMaterial::Adobe, 32)),    meanAlbedo(makeFacadeTextures(FacadeMaterial::Concrete, 32))};
    const int i = static_cast<int>(m);
    return cache[i >= 0 && i < 6 ? i : 1];
}

fuhgl::math::Vec3 roofAverageColor(RoofMaterial m) {
    static const fuhgl::math::Vec3 cache[6] = {
        meanAlbedo(makeRoofTextures(RoofMaterial::ClayTiles, 32)),    meanAlbedo(makeRoofTextures(RoofMaterial::Slate, 32)),
        meanAlbedo(makeRoofTextures(RoofMaterial::WoodShingles, 32)), meanAlbedo(makeRoofTextures(RoofMaterial::Thatch, 32)),
        meanAlbedo(makeRoofTextures(RoofMaterial::Metal, 32)),        meanAlbedo(makeRoofTextures(RoofMaterial::Membrane, 32))};
    const int i = static_cast<int>(m);
    return cache[i >= 0 && i < 6 ? i : 0];
}

} // namespace fuhglgraphics::procedural
