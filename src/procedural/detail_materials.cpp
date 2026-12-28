#include <fuhglgraphics/procedural/detail_materials.hpp>

#include "material_bake_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <tuple>

namespace fuhglgraphics::procedural {
using namespace matbake;
using fuhgl::math::Vec2;
using fuhgl::math::Vec3;
using fuhgl::render::MeshData;

const char* detailMaterialName(DetailMaterial m) {
    static const char* names[] = {"plain", "planks", "timber", "bark", "thatch", "hay", "rock", "iron", "cloth", "skin", "leaves", "soil", "masonry", "glow", "rags", "decay", "leather", "fur", "wool", "feathers", "scales", "horn", "brass"};
    static_assert(sizeof(names) / sizeof(*names) == static_cast<int>(DetailMaterial::Count));
    static_assert(static_cast<int>(DetailMaterial::Count) <= kDetailGrid * kDetailGrid);
    const int i = static_cast<int>(m);
    return i >= 0 && i < static_cast<int>(DetailMaterial::Count) ? names[i] : nullptr;
}

Vec2 detailTileMeters(DetailMaterial m) {
    switch (m) {
        case DetailMaterial::Planks: return {1.f, 1.6f};
        case DetailMaterial::Timber: return {.5f, 1.4f};
        case DetailMaterial::Bark: return {.7f, 1.2f};
        case DetailMaterial::Thatch: return {2.f, 2.f};
        case DetailMaterial::Hay: return {1.f, 1.f};
        case DetailMaterial::Rock: return {1.4f, 1.4f};
        case DetailMaterial::Iron: return {.5f, .5f};
        case DetailMaterial::Cloth: return {.4f, .4f};
        case DetailMaterial::Skin: return {.5f, .5f};
        case DetailMaterial::Leaves: return {1.f, 1.f};
        case DetailMaterial::Soil: return {1.4f, 1.4f};
        case DetailMaterial::Masonry: return {1.8f, 1.8f};
        case DetailMaterial::Rags: return {.7f, .7f};
        case DetailMaterial::Decay: return {.6f, .6f};
        case DetailMaterial::Leather: return {.24f, .24f};
        case DetailMaterial::Fur: return {.26f, .30f};
        case DetailMaterial::Wool: return {.28f, .28f};
        case DetailMaterial::Feathers: return {.16f, .24f};
        case DetailMaterial::Scales: return {.50f, .50f};
        case DetailMaterial::Horn: return {.16f, .25f};
        case DetailMaterial::Brass: return {.20f, .20f};
        default: return {1.f, 1.f};
    }
}

namespace {
constexpr float kTau = 6.2831853f;

float frac(float x) { return x - std::floor(x); }
Vec3 grey(float v) { return {v, v, v}; }

/// Noise stretched along v: `across` cells per tile in u, `along` in v.
float grain(float u, float v, int across, int along, std::uint32_t seed) {
    const float x = u * static_cast<float>(across), y = v * static_cast<float>(along);
    const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
    const auto at = [&](int i, int j) { return hashf(((i % across) + across) % across, ((j % along) + along) % along, seed); };
    const float fx = smooth(0.f, 1.f, x - static_cast<float>(x0)), fy = smooth(0.f, 1.f, y - static_cast<float>(y0));
    const float a = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * fx, b = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * fx;
    return a + (b - a) * fy;
}

/// Distance to the nearest point of a jittered lattice of n x m cells, in cell sizes; `id` = its hash.
float cells(float u, float v, int n, int m, std::uint32_t seed, float& id, float* dx = nullptr, float* dy = nullptr) {
    const float x = u * static_cast<float>(n), y = v * static_cast<float>(m);
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    float best = 1e9f;
    for (int oy = -1; oy <= 1; ++oy)
        for (int ox = -1; ox <= 1; ++ox) {
            const int cx = ix + ox, cy = iy + oy, wx = ((cx % n) + n) % n, wy = ((cy % m) + m) % m;
            const float px = x - static_cast<float>(cx) - .15f - .7f * hashf(wx, wy, seed), py = y - static_cast<float>(cy) - .15f - .7f * hashf(wx, wy, seed + 1);
            const float d = std::hypot(px, py);
            if (d >= best) continue;
            best = d;
            id = hashf(wx, wy, seed + 2);
            if (dx) *dx = px;
            if (dy) *dy = py;
        }
    return best;
}

Texel wood(float u, float v, std::uint32_t seed) {
    const float bend = .02f * std::sin(kTau * v + 6.f * hashf(3, 1, seed));
    const float fine = grain(u + bend, v, 44, 3, seed), broad = grain(u + bend, v, 11, 2, seed + 1);
    const float crack = smooth(.80f, .93f, grain(u + bend, v, 16, 4, seed + 2)) * smooth(.35f, .6f, fine);
    Texel t;
    t.h = .62f + .16f * fine + .22f * broad - .55f * crack;
    t.c = grey((.72f + .18f * fine + .22f * broad) * (1.f - .5f * crack));
    return t;
}

Texel planks(float u, float v) {
    const int boards = 5;
    const float x = u * boards;
    const int board = static_cast<int>(std::floor(x)) % boards;
    const float f = frac(x), tone = hashf(board, 0, 21);
    Texel t = wood(u, frac(v + .37f * static_cast<float>(board)), 30u + static_cast<std::uint32_t>(board) * 7u);
    const float edge = std::min(f, 1.f - f), gap = smooth(.02f, .075f, edge);
    const float end = std::fabs(frac(v + .29f * static_cast<float>(board)) - .5f), butt = smooth(.003f, .012f, end);
    const float nail = 1.f - smooth(.05f, .08f, std::hypot((f - .5f), (end - .03f) * 8.f));
    t.h = (t.h * .8f + .2f + .1f * (tone - .5f)) * gap * (.3f + .7f * butt) - .2f * nail;
    t.c = t.c * (.84f + .32f * tone) * (.35f + .65f * gap) * (.5f + .5f * butt) * (1.f - .6f * nail);
    return t;
}

Texel bark(float u, float v) {
    const float bend = .05f * (pnoise(u, v, 4, 41) - .5f), a = grain(u + bend, v, 13, 5, 42), b = grain(u + bend, v, 29, 9, 43);
    const float ridge = 1.f - std::fabs(2.f * a - 1.f);
    Texel t;
    t.h = .15f + .65f * smooth(.1f, .75f, ridge) + .2f * b;
    t.c = grey(.48f + .5f * t.h);
    return t;
}

Texel thatch(float u, float v) {
    const float row = v * 3.f, level = frac(row + .1f * (pnoise(u, v, 9, 51) - .5f)); // 0 = lower edge of a layer
    const float straw = grain(u + .012f * std::sin(kTau * 3.f * v), v, 88, 6, 52), bundle = grain(u, v, 17, 3, 53);
    const float step = smooth(0.f, .1f, level);
    Texel t;
    t.h = (.35f + .45f * (1.f - level)) * step + .28f * straw * (.5f + .5f * bundle);
    t.c = grey((.55f + .42f * straw + .18f * bundle) * (.55f + .45f * step));
    return t;
}

Texel hay(float u, float v) {
    const float a = grain(u + .08f * std::sin(kTau * v), v, 60, 7, 61), b = grain(v + .1f * std::sin(kTau * u), u, 52, 6, 62), lump = pfbm(u, v, 5, 3, 63);
    const float top = std::max(a, b * .95f);
    Texel t;
    t.h = .15f + .5f * top + .35f * lump;
    t.c = grey(.42f + .5f * top + .25f * lump);
    return t;
}

Texel rock(float u, float v) {
    float id = 0.f, id2 = 0.f;
    const float d = cells(u + .06f * pnoise(u, v, 7, 71), v + .06f * pnoise(u, v, 7, 72), 4, 4, 73, id), e = cells(u, v, 11, 11, 76, id2);
    const float rough = pfbm(u, v, 16, 3, 79), crack = 1.f - smooth(0.f, .035f, std::fabs(pfbm(u, v, 5, 4, 80) - .5f));
    Texel t;
    t.h = .45f + .25f * id - .18f * d + .12f * id2 - .08f * e + .22f * rough - .35f * crack;
    t.c = grey((.66f + .2f * id + .26f * (rough - .5f) + .1f * id2) * (1.f - .4f * crack));
    return t;
}

Texel iron(float u, float v) {
    float id = 0.f;
    const float d = cells(u, v, 9, 9, 81, id), rust = smooth(.55f, .75f, pfbm(u, v, 6, 3, 84));
    Texel t;
    t.h = .55f + .4f * std::min(1.f, d) + .08f * (id - .5f) + .1f * rust * pnoise(u, v, 64, 85);
    t.c = Vec3{1.f + .25f * rust, 1.f - .02f * rust, 1.f - .2f * rust} * (.72f + .3f * d);
    return t;
}

Texel cloth(float u, float v) {
    const float n = 22.f, a = u * n, b = v * n;
    const bool over = ((static_cast<int>(a) + static_cast<int>(b)) & 1) == 0;
    const float pa = std::sin(3.14159265f * frac(a)), pb = std::sin(3.14159265f * frac(b));
    const float weave = over ? pa * (.6f + .4f * pb) : pb * (.6f + .4f * pa), fold = pfbm(u, v, 3, 3, 91), worn = pfbm(u, v, 12, 2, 92);
    Texel t;
    t.h = .25f + .3f * weave + .45f * fold;
    t.c = grey(.55f + .22f * weave + .3f * fold + .15f * (worn - .5f));
    return t;
}

Texel skin(float u, float v) {
    float id = 0.f;
    const float pores = cells(u, v, 26, 26, 101, id), blotch = pfbm(u, v, 4, 4, 104), vein = 1.f - smooth(0.f, .03f, std::fabs(pfbm(u, v, 4, 3, 105) - .5f));
    Texel t;
    t.h = .45f + .25f * std::min(1.f, pores) + .3f * blotch + .12f * vein;
    t.c = grey(.62f + .4f * blotch + .08f * id - .14f * vein);
    return t;
}

Texel rags(float u, float v) {
    const float n = 60.f, a = u * n, b = v * n;
    const bool over = ((static_cast<int>(a) + static_cast<int>(b)) & 1) == 0;
    const float weave = std::sin(3.14159265f * frac(over ? a : b));
    // creases: narrow valleys between soft folds that mostly hang down
    const float hang = pnoise(u + .05f * std::sin(kTau * v), v, 9, 151) * .5f + grain(u + .06f * std::sin(kTau * v + 1.f), v, 8, 2, 152) * .5f;
    const float crease = 1.f - smooth(0.f, .16f, std::fabs(hang - .5f)), fold = pfbm(u, v, 3, 3, 153);
    const float stain = smooth(.42f, .74f, pfbm(u, v, 6, 5, 154)), worn = smooth(.50f, .80f, pfbm(u, v, 6, 3, 155));
    float id = 0.f, dx = 0.f, dy = 0.f;
    cells(u, v, 5, 5, 156, id, &dx, &dy);
    const float tear = id > .62f ? 1.f - smooth(.03f, .07f, std::hypot(dx * .32f, dy * 1.6f) + .05f * pnoise(u, v, 40, 157)) : 0.f; // a slit, frayed
    Texel t;
    t.h = std::max(0.f, .30f + .10f * weave + .50f * fold - .20f * crease - .35f * tear);
    t.c = Vec3{1.f, 1.f - .06f * stain, 1.f - .16f * stain} * ((.60f + .07f * weave + .22f * fold + .10f * worn) * (1.f - .15f * crease) * (1.f - .28f * stain) * (1.f - .8f * tear));
    return t;
}

Texel decay(float u, float v) {
    float id = 0.f;
    const float pores = cells(u, v, 30, 30, 161, id), lump = pfbm(u, v, 5, 4, 162);
    const float bruise = smooth(.44f, .74f, pfbm(u, v, 4, 5, 163)), rot = smooth(.46f, .72f, pfbm(u, v, 7, 5, 164));
    const float vein = 1.f - smooth(0.f, .028f, std::fabs(pfbm(u + .03f * pnoise(u, v, 9, 165), v, 4, 3, 166) - .5f));
    const float sore = smooth(.72f, .77f, pfbm(u, v, 9, 4, 167)), rim = smooth(.65f, .72f, pfbm(u, v, 9, 4, 167)) - sore;
    Texel t;
    t.h = std::max(0.f, .45f + .10f * std::min(1.f, pores) + .35f * lump + .12f * vein - .35f * sore + .10f * rim);
    Vec3 c = Vec3{1.f, 1.f, 1.f} * (.60f + .24f * lump + .05f * id);
    c = {c.x * (1.f - .10f * bruise), c.y * (1.f - .30f * bruise), c.z * (1.f + .04f * bruise)};             // livid
    c = {c.x * (1.f - .30f * rot), c.y * (1.f - .22f * rot), c.z * (1.f - .50f * rot)};                      // brown-green
    c = {c.x * (1.f - .34f * vein), c.y * (1.f - .28f * vein), c.z * (1.f - .10f * vein)};
    c = {c.x * (1.f + .25f * sore - .1f * rim), c.y * (1.f - .80f * sore - .3f * rim), c.z * (1.f - .72f * sore - .3f * rim)}; // raw flesh
    t.c = c;
    return t;
}

Texel leaves(float u, float v) {
    Texel t;
    t.h = .05f;
    t.c = grey(.32f);
    for (int layer = 0; layer < 3; ++layer) { // overlapping leaves with a midrib
        float id = 0.f, dx = 0.f, dy = 0.f;
        const int n = 7 + layer;
        cells(frac(u + .31f * static_cast<float>(layer)), frac(v + .17f * static_cast<float>(layer)), n, n, 111u + 5u * static_cast<std::uint32_t>(layer), id, &dx, &dy);
        const float a = kTau * id, x = std::cos(a) * dx + std::sin(a) * dy, y = std::cos(a) * dy - std::sin(a) * dx;
        const float shape = 1.f - std::hypot(x / .62f, y / .34f);
        if (shape <= 0.f) continue;
        const float rib = 1.f - smooth(0.f, .035f, std::fabs(y)), h = .3f + .22f * static_cast<float>(layer) + .2f * shape;
        if (h < t.h) continue;
        t.h = h + .05f * rib;
        t.c = grey((.58f + .13f * static_cast<float>(layer) + .22f * frac(id * 7.f)) * (.75f + .4f * smooth(0.f, .35f, shape)) + .1f * rib);
    }
    return t;
}

Texel soil(float u, float v) {
    float id = 0.f;
    const float d = cells(u, v, 13, 13, 131, id), lump = pfbm(u, v, 6, 4, 134), dome = std::max(0.f, 1.f - d * (1.3f + id));
    Texel t;
    t.h = .2f + .35f * lump + .45f * dome;
    t.c = grey(.5f + .3f * lump + .3f * dome + .1f * (id - .5f));
    return t;
}

Texel masonry(float u, float v) {
    const int rows = 6, columns = 4;
    const float y = v * rows + .35f * (pnoise(u, v, 5, 141) - .5f);
    const int row = ((static_cast<int>(std::floor(y)) % rows) + rows) % rows;
    const float x = u * columns + hashf(row, 0, 142) + .3f * (pnoise(u, v, 9, 143) - .5f);
    const int column = ((static_cast<int>(std::floor(x)) % columns) + columns) % columns;
    const Cell c{column, row, frac(x), frac(y)};
    const float face = blockProfile(c, .03f, .05f, .12f), tone = hashf(column, row, 144), rough = pfbm(u, v, 18, 3, 145);
    Texel t;
    t.h = .1f + face * (.6f + .15f * tone + .18f * rough);
    t.c = grey((.42f + .5f * face) * (.8f + .3f * tone + .2f * (rough - .5f)));
    return t;
}

// NPC materials reuse the existing periodic cell, grain and fBm helpers. Heights are
// deliberately shallow: broad body shapes remain geometry and the texture only adds relief.
Texel leather(float u, float v) {
    float id = 0.f;
    const float pore = cells(u, v, 28, 28, 241, id);
    const float crease = 1.f - smooth(.012f, .055f, std::fabs(pfbm(u, v, 7, 3, 244) - .5f));
    const float pebble = smooth(.08f, .48f, pore), wear = pfbm(u, v, 5, 3, 245);
    return {grey(.62f + .18f * pebble + .18f * wear - .13f * crease),
            .52f + .27f * pebble + .09f * id - .25f * crease};
}

Texel fur(float u, float v) {
    const float bend = .022f * std::sin(kTau * v) + .015f * (pnoise(u, v, 4, 251) - .5f);
    const float strands = grain(u + bend, v, 84, 6, 252);
    const float clumps = grain(u + bend, v, 21, 4, 253);
    return {grey(.55f + .31f * strands + .21f * clumps), .30f + .45f * strands + .20f * clumps};
}

Texel wool(float u, float v) {
    float id = 0.f;
    const float distance = cells(u + .025f * pnoise(u, v, 9, 261), v, 17, 17, 262, id);
    const float tuft = 1.f - smooth(.08f, .72f, distance);
    const float fibre = pfbm(u, v, 45, 2, 265);
    return {grey(.50f + .34f * tuft + .20f * fibre + .08f * id),
            .18f + .56f * tuft + .19f * fibre};
}

/// Reuse the staggered row profile of masonry, with rounded tips instead of flat blocks.
Texel plates(float u, float v, bool feather) {
    const int rows = feather ? 10 : 8, columns = feather ? 7 : 9;
    const float rowPosition = v * static_cast<float>(rows);
    const int row = static_cast<int>(std::floor(rowPosition));
    const float across = u * static_cast<float>(columns) + .5f * static_cast<float>(row & 1);
    const int column = static_cast<int>(std::floor(across));
    const float x = 2.f * frac(across) - 1.f, y = frac(rowPosition);
    const float tip = smooth(.04f, .22f, y - .20f * x * x);
    const float border = smooth(.01f, .13f, 1.f - std::fabs(x));
    const float tone = hashf((column % columns + columns) % columns, (row % rows + rows) % rows, feather ? 271 : 281);
    const float ribs = feather ? .10f * grain(u + .04f * std::sin(kTau * v), v, 70, 18, 272) : .08f * pnoise(u, v, 36, 282);
    const float body = tip * border * (.45f + .35f * (1.f - y));
    return {grey(.51f + .39f * body + .12f * tone + ribs), .20f + body + ribs};
}

Texel horn(float u, float v) {
    const float ridge = grain(u, v, 44, 5, 291);
    const float bands = grain(v, u, 18, 4, 292);
    return {grey(.60f + .23f * ridge + .16f * bands), .45f + .25f * ridge + .16f * bands};
}

Texel brass(float u, float v) {
    const float fine = pfbm(u, v, 24, 3, 301), marks = grain(u, v, 36, 4, 302);
    // Neutral to preserve the gold/copper colour supplied by the mesh.
    return {grey(.66f + .14f * fine + .16f * marks), .55f + .15f * fine + .14f * marks};
}

Texel sample(DetailMaterial m, float u, float v) {
    switch (m) {
        case DetailMaterial::Planks: return planks(u, v);
        case DetailMaterial::Timber: return wood(u, v, 11);
        case DetailMaterial::Bark: return bark(u, v);
        case DetailMaterial::Thatch: return thatch(u, v);
        case DetailMaterial::Hay: return hay(u, v);
        case DetailMaterial::Rock: return rock(u, v);
        case DetailMaterial::Iron: return iron(u, v);
        case DetailMaterial::Cloth: return cloth(u, v);
        case DetailMaterial::Skin: return skin(u, v);
        case DetailMaterial::Leaves: return leaves(u, v);
        case DetailMaterial::Soil: return soil(u, v);
        case DetailMaterial::Masonry: return masonry(u, v);
        case DetailMaterial::Rags: return rags(u, v);
        case DetailMaterial::Decay: return decay(u, v);
        case DetailMaterial::Leather: return leather(u, v);
        case DetailMaterial::Fur: return fur(u, v);
        case DetailMaterial::Wool: return wool(u, v);
        case DetailMaterial::Feathers: return plates(u, v, true);
        case DetailMaterial::Scales: return plates(u, v, false);
        case DetailMaterial::Horn: return horn(u, v);
        case DetailMaterial::Brass: return brass(u, v);
        default: return {grey(kDetailBrightness), 1.f};
    }
}

/// Depth of the parallax (share of a tile) and strength of the normal map.
struct Relief { float depth, normal; };
Relief reliefOf(DetailMaterial m) {
    switch (m) {
        case DetailMaterial::Planks: return {.018f, 3.f};
        case DetailMaterial::Timber: return {.014f, 3.f};
        case DetailMaterial::Bark: return {.035f, 3.5f};
        case DetailMaterial::Thatch: return {.045f, 3.f};
        case DetailMaterial::Hay: return {.045f, 3.f};
        case DetailMaterial::Rock: return {.03f, 3.5f};
        case DetailMaterial::Iron: return {.01f, 2.f};
        case DetailMaterial::Cloth: return {.012f, 1.6f};
        case DetailMaterial::Skin: return {.012f, 1.8f};
        case DetailMaterial::Leaves: return {.05f, 3.f};
        case DetailMaterial::Soil: return {.04f, 3.f};
        case DetailMaterial::Masonry: return {.04f, 4.f};
        case DetailMaterial::Rags: return {.014f, 2.4f};
        case DetailMaterial::Decay: return {.014f, 2.4f};
        case DetailMaterial::Leather: return {.008f, 1.5f};
        case DetailMaterial::Fur: return {.005f, 1.8f};
        case DetailMaterial::Wool: return {.017f, 2.4f};
        case DetailMaterial::Feathers: return {.012f, 1.8f};
        case DetailMaterial::Scales: return {.020f, 2.3f};
        case DetailMaterial::Horn: return {.006f, 1.2f};
        case DetailMaterial::Brass: return {.004f, .8f};
        default: return {0.f, 0.f};
    }
}
constexpr float kAtlasDepth = .05f;

float mean(const MaterialTextureSet& t) {
    double sum = 0.;
    for (std::size_t i = 0; i < t.albedo.size(); i += 4) sum += .3 * t.albedo[i] + .59 * t.albedo[i + 1] + .11 * t.albedo[i + 2];
    return static_cast<float>(sum / (255. * static_cast<double>(t.albedo.size() / 4)));
}
void brighten(MaterialTextureSet& t, float to) {
    const float k = to / std::max(.01f, mean(t));
    for (std::size_t i = 0; i < t.albedo.size(); ++i)
        if (i % 4 != 3) t.albedo[i] = static_cast<unsigned char>(std::min(255.f, static_cast<float>(t.albedo[i]) * k + .5f));
}
} // namespace

MaterialTextureSet makeDetailAtlas(int cell) {
    cell = std::clamp(cell, 32, 1024) / 16 * 16;
    const int pad = cell / 16, inner = cell - 2 * pad, size = cell * kDetailGrid;
    MaterialTextureSet out;
    out.size = size;
    out.parallaxScale = kAtlasDepth;
    out.roughness = .85f;
    const auto pixels = static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4;
    out.albedo.assign(pixels, static_cast<unsigned char>(kDetailBrightness * 255.f + .5f));
    out.height.assign(pixels, 255);
    out.normal.assign(pixels, 255);
    for (std::size_t i = 0; i < pixels; i += 4) out.normal[i] = out.normal[i + 1] = 128;
    for (int k = 0; k < static_cast<int>(DetailMaterial::Count); ++k) {
        const auto m = static_cast<DetailMaterial>(k);
        const Relief relief = reliefOf(m);
        MaterialTextureSet tile = bake(inner, detailTileMeters(m), relief.depth, .85f, relief.normal, [&](float u, float v) { return sample(m, u, v); });
        brighten(tile, kDetailBrightness);
        for (int y = 0; y < cell; ++y)
            for (int x = 0; x < cell; ++x) {
                const std::size_t from = (static_cast<std::size_t>((y - pad + inner) % inner) * static_cast<std::size_t>(inner) + static_cast<std::size_t>((x - pad + inner) % inner)) * 4;
                const std::size_t to = (static_cast<std::size_t>(k / kDetailGrid * cell + y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(k % kDetailGrid * cell + x)) * 4;
                for (std::size_t c = 0; c < 4; ++c) {
                    out.albedo[to + c] = tile.albedo[from + c];
                    out.normal[to + c] = tile.normal[from + c];
                    // one depth for the whole atlas: shallow materials use only its upper part
                    out.height[to + c] = c == 3 ? 255 : static_cast<unsigned char>(255.f - (255.f - static_cast<float>(tile.height[from + c])) * relief.depth / kAtlasDepth + .5f);
                }
            }
    }
    return out;
}

MaterialTextureSet makeTrackTextures(int size) {
    return bake(size, {1.f, 4.f}, .035f, .95f, 5.f, [](float u, float v) {
        const float drift = .1f * (pnoise(.5f, v, 3, 201) - .5f) + .04f * (pnoise(.5f, v, 9, 202) - .5f);
        const float x = 2.f * (u - .5f) + drift, a = std::fabs(x), broad = pfbm(u, v, 5, 4, 203), fine = pfbm(u, v, 40, 2, 204);
        const float rut = std::exp(-std::pow((a - .43f) / .13f, 2.f));
        // bare earth between the verges; the crown keeps its grass in tufts
        const float verge = smooth(.93f, .66f, a + .5f * (broad - .5f)), crown = smooth(.3f, .12f, a + .3f * (broad - .5f));
        const float earth = verge * (1.f - .85f * crown);
        float id = 0.f, tuftId = 0.f;
        const float stone = cells(u, v, 24, 37, 205, id), size1 = .22f + .3f * frac(id * 9.f);
        const float pebble = frac(id * 5.f) > .52f ? std::sqrt(std::max(0.f, 1.f - stone * stone / (size1 * size1))) * earth * (1.f - .6f * rut) : 0.f;
        const float tuft = std::max(0.f, 1.f - 1.5f * cells(u, v, 16, 46, 209, tuftId)) * (1.f - earth);
        const float blades = grain(u, v, 120, 90, 212) * (1.f - earth);
        const float hoof = rut * smooth(.55f, .8f, pnoise(u, v, 26, 213));
        const float crack = earth * (1.f - smooth(0.f, .03f, std::fabs(pfbm(u, v, 8, 3, 214) - .5f)));
        Texel t;
        t.h = .62f - .5f * rut * verge + .12f * (broad - .5f) + .1f * (fine - .5f) + .22f * pebble + .3f * tuft + .1f * blades - .1f * hoof - .12f * crack;
        const Vec3 dry{1.72f, 1.02f, 1.75f}, damp{1.12f, .66f, 1.12f}, chip{2.0f, 1.32f, 2.35f};
        Vec3 ground = dry + (damp - dry) * std::min(1.f, rut * (.75f + .5f * (broad - .5f)));
        ground = ground * (.8f + .3f * fine + .16f * (broad - .5f)) * (1.f - .25f * crack - .15f * hoof);
        ground = ground + (chip * (.75f + .4f * frac(id * 13.f)) - ground) * smooth(0.f, .3f, pebble);
        const Vec3 grass = Vec3{1.f, 1.f, 1.f} * (.82f + .3f * blades + .22f * tuft);
        // the outer edge is exactly the ground around
        const Vec3 c = grass + (ground - grass) * smooth(.35f, .65f, earth + .35f * (fine - .5f));
        const float rim = smooth(.86f, .99f, 2.f * std::fabs(u - .5f));
        t.c = (c + (Vec3{1.f, 1.f, 1.f} - c) * rim) * (1.f / kTrackGain);
        t.h = t.h + (.62f - t.h) * rim;
        return t;
    });
}

MaterialTextureSet makeCropRowTextures(int size) {
    MaterialTextureSet set = bake(size, {4.f, 2.4f}, .05f, .95f, 4.f, [](float u, float v) {
        const float sway = .012f * std::sin(kTau * v) + .02f * (pnoise(u, v, 12, 221) - .5f);
        const float wave = .5f - .5f * std::cos(kTau * 4.f * (u + sway));
        float id = 0.f;
        const float plant = std::max(0.f, 1.f - 1.25f * cells(u, v, 16, 18, 222, id)), blades = grain(u, v, 90, 60, 225), clod = pfbm(u, v, 14, 3, 226);
        const float crest = smooth(.25f, .85f, wave + .35f * (clod - .5f));
        Texel t;
        t.h = .08f + .55f * crest + crest * (.22f * plant + .15f * blades) + .12f * clod * (1.f - crest);
        t.c = grey((.42f + .42f * crest) * (.82f + .22f * blades + .2f * plant + .2f * (clod - .5f)));
        return t;
    });
    brighten(set, kRowBrightness);
    return set;
}

MaterialTextureSet makeTurfTextures(int size) {
    MaterialTextureSet set = bake(size, {3.f, 3.f}, .025f, .95f, 4.f, [](float u, float v) {
        float id = 0.f, dx = 0.f, dy = 0.f, id2 = 0.f;
        const float tuft = cells(u + .035f * pnoise(u, v, 24, 254), v + .035f * pnoise(u, v, 24, 255), 19, 19, 241, id, &dx, &dy), clover = cells(u, v, 34, 34, 245, id2);
        // blades fan out from the middle of their tuft
        const float angle = std::atan2(dy, dx), fan = .5f + .5f * std::sin(angle * 5.f + 40.f * id + 9.f * pnoise(u, v, 60, 256));
        const float dome = std::max(0.f, 1.f - 1.25f * tuft), mat = grain(u + .03f * pnoise(u, v, 9, 249), v, 150, 70, 250), broad = pfbm(u, v, 4, 4, 251);
        const float bare = smooth(.66f, .74f, pfbm(u, v, 7, 3, 252));
        Texel t;
        t.h = (.2f + .45f * dome * (.6f + .4f * fan) + .2f * mat + .15f * broad + .1f * (clover < .3f ? 1.f : 0.f)) * (1.f - .55f * bare);
        const float shade = (.62f + .22f * dome * fan + .26f * mat + .1f * (broad - .5f) + .07f * (id - .5f)) * (1.f - .1f * bare);
        t.c = Vec3{1.f + .05f * (id - .5f), 1.f, 1.f - .05f * (id - .5f)} * shade;
        return t;
    });
    brighten(set, kDetailBrightness);
    return set;
}

MaterialTextureSet makeBeamTextures(int size) {
    MaterialTextureSet set = bake(size, {1.6f, 1.f}, .02f, .85f, 4.f, [](float u, float v) {
        Texel t = wood(v, u, 231); // the grain runs along u
        const float edge = std::min(v, 1.f - v), round = smooth(0.f, .16f, edge + .03f * (pnoise(u, v, 9, 232) - .5f));
        t.h = t.h * (.25f + .75f * round);
        t.c = t.c * (.5f + .5f * round);
        return t;
    });
    brighten(set, kDetailBrightness);
    return set;
}

void projectDetail(std::vector<MeshData>& frames, const std::vector<DetailRule>& rules, float size) {
    if (frames.empty() || rules.empty()) return;
    constexpr std::size_t stride = MeshData::kFloatsPerVertex;
    const MeshData& rest = frames[0];
    // The existing projection is valid for one mesh as well. If animation frames
    // are rebuilt independently (e.g. CSG animals), project them separately rather
    // than silently leaving the whole clip without valid atlas coordinates.
    const bool sharedTopology = std::all_of(frames.begin(), frames.end(), [&](const MeshData& frame) {
        return frame.vertices.size() == rest.vertices.size() && frame.indices == rest.indices;
    });
    if (!sharedTopology) {
        for (MeshData& frame : frames) {
            std::vector<MeshData> one;
            one.push_back(std::move(frame));
            projectDetail(one, rules, size);
            frame = std::move(one.front());
        }
        return;
    }
    if (rest.indices.empty()) return;
    const auto position = [&](std::uint32_t v) { const float* p = &rest.vertices[v * stride]; return Vec3{p[0], p[1], p[2]}; };

    // Connected parts (equal positions count as one point): boards and posts have their grain along the longest side.
    std::vector<std::uint32_t> parent(rest.vertexCount());
    std::iota(parent.begin(), parent.end(), 0u);
    const auto root = [&](std::uint32_t v) {
        while (parent[v] != v) v = parent[v] = parent[parent[v]];
        return v;
    };
    std::map<std::array<int, 3>, std::uint32_t> places;
    for (std::uint32_t v = 0; v < parent.size(); ++v) {
        const Vec3 p = position(v);
        const std::array<int, 3> key{static_cast<int>(std::lround(p.x * 2000.f)), static_cast<int>(std::lround(p.y * 2000.f)), static_cast<int>(std::lround(p.z * 2000.f))};
        const auto found = places.emplace(key, v);
        if (!found.second) parent[root(v)] = root(found.first->second);
    }
    for (std::size_t i = 0; i + 2 < rest.indices.size(); i += 3)
        for (std::size_t k = 1; k < 3; ++k) parent[root(rest.indices[i + k])] = root(rest.indices[i]);
    struct Box { Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f}; };
    std::map<std::uint32_t, Box> boxes;
    for (std::uint32_t v = 0; v < parent.size(); ++v) {
        Box& b = boxes[root(v)];
        const Vec3 p = position(v);
        b.lo = {std::min(b.lo.x, p.x), std::min(b.lo.y, p.y), std::min(b.lo.z, p.z)};
        b.hi = {std::max(b.hi.x, p.x), std::max(b.hi.y, p.y), std::max(b.hi.z, p.z)};
    }

    const auto light = [](const Vec3& c) { return std::max(1e-3f, .3f * c.x + .59f * c.y + .11f * c.z); };
    const auto materialOf = [&](const Vec3& c) {
        float best = .09f;
        DetailMaterial found = DetailMaterial::Plain;
        for (const DetailRule& rule : rules) {
            const float a = light(c), b = light(rule.color), l = std::log(a / b);
            const Vec3 d = c * (1.f / a) - rule.color * (1.f / b);
            const float far = .3f * d.x * d.x + .5f * d.y * d.y + .12f * d.z * d.z + .03f * l * l;
            if (far < best) { best = far; found = rule.material; }
        }
        return found;
    };

    // Same vertex, same projection -> shared; otherwise a copy.
    using Key = std::tuple<std::uint32_t, int, int, int>;
    std::map<Key, std::uint32_t> made;
    std::vector<std::uint32_t> indices, source;
    std::vector<Vec2> uvs;
    indices.reserve(rest.indices.size());
    for (std::size_t i = 0; i + 2 < rest.indices.size(); i += 3) {
        const std::uint32_t* corner = &rest.indices[i];
        const Vec3 a = position(corner[0]), b = position(corner[1]), c = position(corner[2]);
        Vec3 tone{0.f, 0.f, 0.f};
        for (int k = 0; k < 3; ++k) {
            const float* p = &rest.vertices[corner[k] * stride];
            tone = tone + Vec3{p[6], p[7], p[8]} * (1.f / 3.f);
        }
        const DetailMaterial material = materialOf(tone);
        const Vec3 n = fuhgl::math::normalize(fuhgl::math::cross(b - a, c - a) + Vec3{0.f, 1e-9f, 0.f});
        const Box& box = boxes[root(corner[0])];
        const Vec3 span = box.hi - box.lo;
        const bool grained = material == DetailMaterial::Planks || material == DetailMaterial::Timber || material == DetailMaterial::Bark ||
            material == DetailMaterial::Fur || material == DetailMaterial::Horn || material == DetailMaterial::Feathers;
        Vec3 up{0.f, 1.f, 0.f};
        if (grained && std::max(span.x, span.z) > span.y * 1.15f) up = span.x >= span.z ? Vec3{1.f, 0.f, 0.f} : Vec3{0.f, 0.f, 1.f};
        // Eight directions and three slopes: neighbours on a round surface share their projection.
        int turn = 0, slope = 0;
        Vec3 facing{0.f, 1.f, 0.f};
        if (std::fabs(n.y) < .92f) {
            turn = static_cast<int>(std::lround(std::atan2(n.x, n.z) / (kTau / 8.f)));
            slope = static_cast<int>(std::lround(std::asin(std::clamp(n.y, -1.f, 1.f)) / (kTau / 8.f)));
            const float yaw = static_cast<float>(turn) * kTau / 8.f, pitch = static_cast<float>(slope) * kTau / 8.f;
            facing = {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
        } else slope = 9;
        if (std::fabs(fuhgl::math::dot(up, facing)) > .9f) up = std::fabs(facing.y) > .9f ? (span.x > span.z ? Vec3{1.f, 0.f, 0.f} : Vec3{0.f, 0.f, 1.f}) : Vec3{0.f, 1.f, 0.f};
        const Vec3 along = fuhgl::math::normalize(up - facing * fuhgl::math::dot(up, facing)), across = fuhgl::math::cross(along, facing);
        const Vec2 tile = detailTileMeters(material);
        // u must stay near 0: measure from the middle of the part
        const Vec3 middle = (box.lo + box.hi) * .5f;
        for (int k = 0; k < 3; ++k) {
            const Key key{corner[k], static_cast<int>(material) * 32 + turn + 8, slope, static_cast<int>(std::lround(along.x * 2.f + along.z * 5.f))};
            const auto found = made.emplace(key, static_cast<std::uint32_t>(source.size()));
            if (found.second) {
                const Vec3 p = position(corner[k]) - middle;
                source.push_back(corner[k]);
                const float u = fuhgl::math::dot(p, across) / (tile.x * size), v = fuhgl::math::dot(p, along) / (tile.y * size);
                uvs.push_back({std::clamp(u, -30.f, 30.f) + kDetailStride * static_cast<float>(material), v});
            }
            indices.push_back(found.first->second);
        }
    }
    for (MeshData& frame : frames) {
        std::vector<float> vertices(source.size() * stride);
        for (std::size_t v = 0; v < source.size(); ++v) {
            std::copy_n(frame.vertices.begin() + static_cast<std::ptrdiff_t>(source[v] * stride), stride, vertices.begin() + static_cast<std::ptrdiff_t>(v * stride));
            vertices[v * stride + 9] = uvs[v].x;
            vertices[v * stride + 10] = uvs[v].y;
        }
        frame.vertices = std::move(vertices);
        frame.indices = indices;
    }
}

} // namespace fuhglgraphics::procedural
