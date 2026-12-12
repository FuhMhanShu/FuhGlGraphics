// Tech demo "Am Milmesgrund" (Plauen, Vogtland): a residential street that runs down into the
// Milmesbach valley, the allotment gardens "Milmesgrund" beside it, the brook and the wooded
// slope behind - on the day the dead walked in.
//
// One scene, a full day: the G38 weather system drives the sun (latitude of Plauen, mid
// October), the moon, the procedural sky, fog, rain and thunderstorms. Sunrise and sunset come
// from the real sun path (the scene is turned so the street looks into the sunrise). At dusk
// the street lamps, lit windows, garden-shed candles, a police car's blue lights, the hazard
// lights of a crashed car and the fires (burning car, oil-drum fire at the barricade) take
// over. Rain wets the asphalt (G22 wetness + puddles + SSR), lightning flashes the sky.
//
// Content: procedural terrain (street embankment, gardens, brook channel, valley slopes),
// asphalt street with curbs, sidewalks, crosswalk, manholes and storm drains, street lamps,
// a bus stop, street-name and allotment signs (bitmap-font textures), 12+ G9 houses
// (HouseGenerator, modern era), Plattenbau blocks on the far hill, 16 allotment parcels with
// garden sheds, fences, hedges, raised beds, greenhouses, rain barrels and garden gnomes,
// G37 trees in autumn colors and instanced grass, cars (parked, crashed, police, burnt out),
// wheelie bins, a barricade, blood - and a horde of G32 procedural zombies.
//
// Usage: fuhglgraphics_milmesgrund_demo [--prefix milmesgrund] [--width 1280] [--height 720]
//          [--frames 10] [--scale 0.75] [--res 1.0] [--zombies 60] [--only <shot>]
//          [--timelapse N] [--doy 288]
//   shots: sonnenaufgang, vormittag, regen, sonnenuntergang, nacht, gewitter
//   --timelapse N: N frames of one day (05:00 -> 05:00 the next morning) from the street camera
//                  with a weather schedule, written as <prefix>_tl_###.png
// Headless (surfaceless EGL) -> PNG. Exit code 2 when no headless GL context is available.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/procedural/grass.hpp>
#include <fuhglgraphics/procedural/hairgen.hpp>
#include <fuhglgraphics/procedural/house.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>
#include <fuhglgraphics/procedural/period_props.hpp>
#include <fuhglgraphics/procedural/prop_asset.hpp>
#include <fuhglgraphics/procedural/vegetation.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/math/noise.hpp>
#include <fuhgl/render.hpp>

#include "../screenshot/png_writer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {

using fuhgl::math::Mat4;
using fuhgl::math::Vec3;
using fuhgl::math::Vec4;
using MD = fuhgl::render::MeshData;
namespace pg = fuhglgraphics::procedural;
namespace fm = fuhgl::math;

struct Args {
    std::string prefix = "milmesgrund";
    std::string only;
    int width = 1280, height = 720, frames = 10;
    float scale = 0.75f, res = 1.f;
    int zombies = 60;
    int timelapse = 0;
    int doy = 288; // mid October: autumn leaves, sunrise ~7:30, sunset ~18:15
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        auto is = [&](const char* s) { return std::strcmp(argv[i], s) == 0 && i + 1 < argc; };
        if (is("--prefix")) a.prefix = argv[++i];
        else if (is("--only")) a.only = argv[++i];
        else if (is("--width")) a.width = std::atoi(argv[++i]);
        else if (is("--height")) a.height = std::atoi(argv[++i]);
        else if (is("--frames")) a.frames = std::atoi(argv[++i]);
        else if (is("--scale")) a.scale = static_cast<float>(std::atof(argv[++i]));
        else if (is("--res")) a.res = static_cast<float>(std::atof(argv[++i]));
        else if (is("--zombies")) a.zombies = std::atoi(argv[++i]);
        else if (is("--timelapse")) a.timelapse = std::atoi(argv[++i]);
        else if (is("--doy")) a.doy = std::atoi(argv[++i]);
    }
    return a;
}

float sstep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
Vec3 mix(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }
Vec3 mul(const Vec3& a, const Vec3& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
float hash01(unsigned h) {
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
    return static_cast<float>(h & 0xffffffu) / 16777216.f;
}

// =========================================================================================
// Layout. Local coordinates: the street runs toward -Z, downhill into the valley. u = lateral
// offset from the street center line (+u = right: gardens, brook, wood; -u = left: houses on
// the slope), v = z. The whole scene is a child of one node turned about Y so the street looks
// into the sunrise of the chosen day.
// =========================================================================================
float streetX(float v) { return v < -90.f ? 0.0009f * (v + 90.f) * (v + 90.f) : 0.f; } // gentle right bend
float streetY(float v) { return 0.045f * v; }                                           // 4.5 % downhill
constexpr float kRoadHalf = 3.1f, kWalkOuter = 5.4f;
constexpr float kBrookU = 50.f;
constexpr float kGardenU0 = 8.5f, kGardenU1 = 45.f, kGardenV0 = -24.f, kGardenV1 = -152.f, kPathU = 26.5f;

struct Pad { float u0, u1, v0, v1, h; };

struct Land {
    fm::Noise n1{3u}, n2{17u}, n3{29u};
    std::vector<Pad> pads; // flattened building sites

    float raw(float u, float v) const {
        const float base = streetY(v);
        const float au = std::fabs(u);
        float h;
        if (au < 5.6f) {
            h = base - 0.15f;
        } else if (u < 0.f) { // left slope: houses on terraces, wood above
            const float a = -u - 5.6f;
            const float rise = 0.05f * a + 0.007f * a * a * sstep(12.f, 40.f, a);
            h = base + 0.1f + 16.f * (1.f - std::exp(-rise / 16.f)) +
                0.8f * sstep(4.f, 18.f, a) * n1.fbm3(u * 0.03f, 0.f, v * 0.03f, 3);
        } else { // right: verge, gardens falling to the brook, wooded slope beyond
            const float a = u - 5.6f;
            h = base + 0.1f - 0.032f * std::min(a, 44.f);
            const float db = std::fabs(u - kBrookU - 2.f * std::sin(v * 0.05f));
            h -= 1.3f * (1.f - sstep(1.2f, 4.0f, db));
            if (u > kBrookU + 3.f) {
                const float b = u - kBrookU - 3.f;
                const float rise = 0.3f * b + 0.002f * b * b;
                h += 26.f * (1.f - std::exp(-rise / 26.f)) + 2.5f * n2.fbm3(u * 0.02f, 1.f, v * 0.02f, 3) * sstep(0.f, 15.f, b);
            }
            h += 0.12f * n3.fbm3(u * 0.2f, 0.f, v * 0.2f, 2) * sstep(0.5f, 3.f, a);
        }
        // the far side of the valley rises behind the bend
        const float far = -v - 240.f;
        if (far > 0.f) h += 20.f * sstep(0.f, 160.f, far) + 3.f * n2.fbm3(u * 0.01f, 5.f, v * 0.01f, 3) * sstep(0.f, 40.f, far);
        // behind the camera the street climbs on
        if (v > 30.f && au > 5.6f) h += 0.04f * (v - 30.f);
        return h;
    }
    float height(float x, float z) const {
        const float u = x - streetX(z), v = z;
        float h = raw(u, v);
        for (const Pad& p : pads) {
            const float du = std::max({p.u0 - u, u - p.u1, 0.f}), dv = std::max({p.v1 - v, v - p.v0, 0.f});
            const float w = 1.f - sstep(0.f, 3.f, std::hypot(du, dv));
            h = h + (p.h - h) * w;
        }
        return h;
    }
    float heightUV(float u, float v) const { return height(u + streetX(v), v); }
};

Vec3 P(const Land& L, float u, float v, float dy = 0.f) { return {u + streetX(v), L.heightUV(u, v) + dy, v}; }
Vec3 S(float u, float v, float dy = 0.f) { return {u + streetX(v), streetY(v) + dy, v}; } // street level
float streetYaw(float v) { // yaw of the street's -Z direction (the bend)
    const float dx = (streetX(v - 0.5f) - streetX(v + 0.5f));
    return std::atan2(-dx, 1.f);
}

// =========================================================================================
// Mesh builder: flat-shaded hexahedra, cylinders, quads into one MeshData (vertex colors)
// =========================================================================================
struct MB {
    MD d;
    Mat4 xf{};
    unsigned base() const { return static_cast<unsigned>(d.vertices.size() / 11); }
    void vtx(const Vec3& p, const Vec3& n, const Vec3& c, float u = 0.f, float v = 0.f) {
        const Vec4 wp = xf * Vec4{p, 1.f};
        const Vec4 wn = xf * Vec4{n, 0.f};
        const Vec3 nn = fm::normalize(Vec3{wn.x, wn.y, wn.z});
        d.vertices.insert(d.vertices.end(), {wp.x, wp.y, wp.z, nn.x, nn.y, nn.z, c.x, c.y, c.z, u, v});
    }
    void quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& e, const Vec3& col,
              const Vec3* uv = nullptr /* 4 x (u,v) packed in 2 Vec3 */) {
        const Vec3 n = fm::normalize(fm::cross(b - a, e - a));
        const unsigned o = base();
        vtx(a, n, col, uv ? uv[0].x : 0.f, uv ? uv[0].y : 0.f);
        vtx(b, n, col, uv ? uv[0].z : 1.f, uv ? uv[1].x : 0.f);
        vtx(c, n, col, uv ? uv[1].y : 1.f, uv ? uv[1].z : 1.f);
        vtx(e, n, col, uv ? uv[2].x : 0.f, uv ? uv[2].y : 1.f);
        d.indices.insert(d.indices.end(), {o, o + 1, o + 2, o, o + 2, o + 3});
    }
    // quad with an outward hint: flips the winding so the normal points away from `inside`
    void quadOut(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& e, const Vec3& col, const Vec3& inside) {
        const Vec3 n = fm::cross(b - a, e - a);
        const Vec3 fc = (a + b + c + e) * 0.25f;
        if (fm::dot(n, fc - inside) >= 0.f) quad(a, b, c, e, col);
        else quad(a, e, c, b, col);
    }
    // c[0..3] bottom ring, c[4..7] top ring (same order)
    void hexa(const Vec3* c, const Vec3& col) {
        Vec3 ctr{0.f, 0.f, 0.f};
        for (int i = 0; i < 8; ++i) ctr = ctr + c[i];
        ctr = ctr * 0.125f;
        quadOut(c[0], c[1], c[2], c[3], col, ctr);
        quadOut(c[4], c[5], c[6], c[7], col, ctr);
        for (int i = 0; i < 4; ++i) {
            const int j = (i + 1) % 4;
            quadOut(c[i], c[j], c[j + 4], c[i + 4], col, ctr);
        }
    }
    void box(const Vec3& ctr, const Vec3& h, const Vec3& col) {
        const Vec3 c[8] = {ctr + Vec3{-h.x, -h.y, -h.z}, ctr + Vec3{h.x, -h.y, -h.z}, ctr + Vec3{h.x, -h.y, h.z},
                           ctr + Vec3{-h.x, -h.y, h.z},  ctr + Vec3{-h.x, h.y, -h.z}, ctr + Vec3{h.x, h.y, -h.z},
                           ctr + Vec3{h.x, h.y, h.z},    ctr + Vec3{-h.x, h.y, h.z}};
        hexa(c, col);
    }
    // box from y0 to y1 with a footprint of half extents (hx, hz) at (x, z)
    void post(float x, float z, float y0, float y1, float hx, float hz, const Vec3& col) {
        box({x, (y0 + y1) * 0.5f, z}, {hx, (y1 - y0) * 0.5f, hz}, col);
    }
    void cyl(const Vec3& p0, const Vec3& p1, float r0, float r1, int segs, const Vec3& col, bool caps = true) {
        const Vec3 ax = fm::normalize(p1 - p0);
        const Vec3 ref = std::fabs(ax.y) < 0.9f ? Vec3{0.f, 1.f, 0.f} : Vec3{1.f, 0.f, 0.f};
        const Vec3 t = fm::normalize(fm::cross(ax, ref)), b = fm::cross(ax, t);
        const unsigned o = base();
        for (int i = 0; i <= segs; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(segs);
            const Vec3 r = t * std::cos(a) + b * std::sin(a);
            const Vec3 n = fm::normalize(r + ax * ((r0 - r1) / std::max(0.01f, fm::length(p1 - p0))));
            vtx(p0 + r * r0, n, col);
            vtx(p1 + r * r1, n, col);
        }
        for (int i = 0; i < segs; ++i) {
            const unsigned a = o + 2u * i;
            d.indices.insert(d.indices.end(), {a, a + 2, a + 1, a + 1, a + 2, a + 3});
        }
        if (!caps) return;
        for (int e = 0; e < 2; ++e) {
            const Vec3 c = e ? p1 : p0;
            const float r = e ? r1 : r0;
            if (r <= 0.f) continue;
            const Vec3 n = e ? ax : ax * -1.f;
            const unsigned cc = base();
            vtx(c, n, col);
            for (int i = 0; i <= segs; ++i) {
                const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(segs);
                vtx(c + (t * std::cos(a) + b * std::sin(a)) * r, n, col);
            }
            for (int i = 0; i < segs; ++i) {
                if (e) d.indices.insert(d.indices.end(), {cc, cc + 1 + i, cc + 2 + i});
                else d.indices.insert(d.indices.end(), {cc, cc + 2 + i, cc + 1 + i});
            }
        }
    }
    // flat disc facing `n` with planar UVs (textured round signs)
    void disc(const Vec3& c, const Vec3& n, const Vec3& up, float r, int segs, const Vec3& col) {
        const Vec3 rt = fm::normalize(fm::cross(up, n)), upv = fm::cross(n, rt);
        const unsigned cc = base();
        vtx(c, n, col, 0.5f, 0.5f);
        for (int i = 0; i <= segs; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(segs);
            const float x = std::cos(a), y = std::sin(a);
            vtx(c + rt * (x * r) + upv * (y * r), n, col, 0.5f + 0.5f * x, 0.5f - 0.5f * y);
        }
        for (int i = 0; i < segs; ++i) d.indices.insert(d.indices.end(), {cc, cc + 1 + i, cc + 2 + i});
    }
    void append(const MD& m) {
        const unsigned o = base();
        for (std::size_t i = 0; i + 10 < m.vertices.size(); i += 11) {
            const float* v = &m.vertices[i];
            vtx({v[0], v[1], v[2]}, {v[3], v[4], v[5]}, {v[6], v[7], v[8]}, v[9], v[10]);
        }
        if (m.indices.empty())
            for (unsigned i = 0; i < m.vertices.size() / 11; ++i) d.indices.push_back(o + i);
        else
            for (unsigned i : m.indices) d.indices.push_back(o + i);
    }
};

Mat4 placeXf(const Vec3& p, float yaw, float tiltX = 0.f, float tiltZ = 0.f) {
    return fm::translate(p) * fm::rotateY(yaw) * fm::rotateX(tiltX) * fm::rotateZ(tiltZ);
}

// =========================================================================================
// Bitmap font (5x8) for the sign textures
// =========================================================================================
const char* glyph(char ch) {
    switch (ch) {
        case 'A': return ".###.#...##...######...##...##...#.....";
        case 'M': return "#...###.###.#.##.#.##...##...##...#.....";
        case 'H': return "#...##...##...#######...##...##...#.....";
        case 'K': return "#...##..#.#.#..##...#.#..#..#.#...#.....";
        case 'G': return ".###.#...##....#.####...##...#.###......";
        case 'V': return "#...##...##...##...##...#.#.#...#.......";
        case 'm': return "..........##.#.#.#.##.#.##.#.##.#.#.....";
        case 'i': return "..#..........##....#....#....#...###.....";
        case 'l': return ".##....#....#....#....#....#...###......";
        case 'e': return "...........###.#...#######....#.###......";
        case 's': return "...........#####.....###.....#####......";
        case 'g': return "...........#####...##...#.####....#.###.";
        case 'r': return "..........#.##.##..##....#....#.........";
        case 'u': return "..........#...##...##...##..##.##.#.....";
        case 'n': return "..........#.##.##..##...##...##...#.....";
        case 'd': return "....#....#.##.##..###...##...#.####.....";
        case '.': return ".........................##...##........";
        default: return "........................................";
    }
}

struct TexImage {
    int w = 0, h = 0;
    std::vector<unsigned char> px;
    void set(int x, int y, const Vec3& c) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        unsigned char* p = &px[(static_cast<std::size_t>(y) * w + x) * 4];
        p[0] = static_cast<unsigned char>(std::clamp(c.x, 0.f, 1.f) * 255.f);
        p[1] = static_cast<unsigned char>(std::clamp(c.y, 0.f, 1.f) * 255.f);
        p[2] = static_cast<unsigned char>(std::clamp(c.z, 0.f, 1.f) * 255.f);
        p[3] = 255;
    }
};
TexImage textImage(const std::string& text, int scale, const Vec3& bg, const Vec3& fg, int border, int pad) {
    TexImage t;
    const int cw = 6 * scale;
    t.w = static_cast<int>(text.size()) * cw + 2 * pad;
    t.h = 8 * scale + 2 * pad;
    t.px.assign(static_cast<std::size_t>(t.w) * t.h * 4, 255);
    for (int y = 0; y < t.h; ++y)
        for (int x = 0; x < t.w; ++x) {
            const bool edge = x < border || y < border || x >= t.w - border || y >= t.h - border;
            const bool gap = x < 2 * border || y < 2 * border || x >= t.w - 2 * border || y >= t.h - 2 * border;
            t.set(x, y, edge ? fg : (gap ? bg : bg));
        }
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char* g = glyph(text[i]);
        for (int gy = 0; gy < 8; ++gy)
            for (int gx = 0; gx < 5; ++gx)
                if (g[gy * 5 + gx] == '#')
                    for (int sy = 0; sy < scale; ++sy)
                        for (int sx = 0; sx < scale; ++sx)
                            t.set(pad + static_cast<int>(i) * cw + gx * scale + sx, pad + gy * scale + sy, fg);
    }
    return t;
}
TexImage busStopImage() { // yellow disc, green ring and a green "H"
    TexImage t;
    t.w = t.h = 128;
    t.px.assign(128 * 128 * 4, 255);
    const Vec3 yellow{0.95f, 0.78f, 0.05f}, green{0.05f, 0.45f, 0.2f};
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x) {
            const float r = std::hypot(x - 63.5f, y - 63.5f);
            t.set(x, y, r > 54.f ? green : yellow);
        }
    const char* g = glyph('H');
    for (int gy = 0; gy < 7; ++gy)
        for (int gx = 0; gx < 5; ++gx)
            if (g[gy * 5 + gx] == '#')
                for (int sy = 0; sy < 9; ++sy)
                    for (int sx = 0; sx < 9; ++sx) t.set(42 + gx * 9 + sx, 32 + gy * 9 + sy, green);
    return t;
}
std::unique_ptr<fuhgl::Texture> upload(const TexImage& img) {
    auto t = std::make_unique<fuhgl::Texture>();
    if (!t->create(fuhgl::Texture::Target::Tex2D)) return t;
    t->bind();
    t->setImage2D(0, fuhgl::gl::GL_RGBA8, img.w, img.h, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, img.px.data());
    t->generateMipmap();
    t->setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR_MIPMAP_LINEAR);
    t->setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    t->setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
    t->setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
    return t;
}

// =========================================================================================
// Zombie: human blueprint -> zombify -> walk pose (optionally reaching arms)
// =========================================================================================
MD zombieMesh(unsigned seed, pg::Sex sex, float age, int res, float walkT, bool reach) {
    pg::HumanTraits t;
    t.sex = sex;
    t.ageYears = age;
    t.skinTone = 0.15f + 0.6f * static_cast<float>(seed % 7) / 6.f;
    t.hairTone = 0.1f + 0.2f * static_cast<float>(seed % 4);
    t.bodyFat = 0.12f + 0.12f * static_cast<float>(seed % 4);
    pg::HumanBlueprint bp = pg::deriveHumanBlueprint(t, seed);
    pg::Skeleton skel = pg::buildHumanSkeleton(bp);
    pg::Anatomy an = pg::deriveHumanAnatomy(bp);
    pg::HumanLook look = pg::deriveHumanLook(t, seed);
    pg::Gait gait = pg::deriveHumanGait(bp);
    pg::ZombieParams zp;
    zp.seed = seed;
    zp.decay = 0.7f + 0.3f * static_cast<float>(seed % 5) / 4.f;
    pg::zombifySkeleton(skel, zp);
    an = pg::zombifyAnatomy(an, skel, zp);
    look = pg::zombifyLook(look, zp);
    gait = pg::zombifyGait(gait, zp);
    std::vector<Vec3> pose = pg::creatureGaitPose(skel, gait, walkT, {});
    if (reach) { // arms stretched forward (+z): they have seen someone
        auto idx = [&](const std::string& n) {
            for (int i = 0; i < static_cast<int>(skel.nodes.size()); ++i)
                if (skel.nodes[i].name == n) return i;
            return -1;
        };
        for (int sd = 0; sd < 2; ++sd) {
            const std::string suf = sd == 0 ? "L" : "R";
            const float sx = sd == 0 ? -1.f : 1.f;
            const int s = idx("shoulder" + suf), e = idx("elbow" + suf), w = idx("wrist" + suf), h = idx("hand" + suf);
            if (s < 0 || e < 0 || w < 0 || h < 0) continue;
            const float lu = fm::length(pose[e] - pose[s]);
            const float lf = fm::length(pose[w] - pose[e]);
            const float lh = fm::length(pose[h] - pose[w]);
            const Vec3 up = fm::normalize(Vec3{sx * 0.15f, sd == 0 ? 0.05f : 0.2f, 1.f});
            const Vec3 fo = fm::normalize(Vec3{-sx * 0.1f, sd == 0 ? -0.1f : 0.05f, 1.f});
            pose[e] = pose[s] + up * lu;
            pose[w] = pose[e] + fo * lf;
            pose[h] = pose[w] + fm::normalize(Vec3{0.f, -1.f, 0.7f}) * lh;
        }
    }
    skel = pg::applyPose(skel, pose);
    pg::SurfaceMasks surf = pg::extractSurface(skel, an, res, {1.f, 1.f, 1.f});
    pg::paintHuman(surf, skel, bp, look, an);
    pg::appendMesh(surf.mesh, pg::generateHair(skel, bp, look, an, {}, seed));
    return surf.mesh;
}

// =========================================================================================
// Cars (car local: +z = front, x = width, y = up, origin = ground center)
// =========================================================================================
struct CarMeshes { MB* paint; MB* glass; MB* dark; MB* chrome; MB* head; MB* tail; };
enum class CarKind { Hatch, Sedan, Kombi, Small, Van };

void buildCar(CarMeshes& cm, const Mat4& xf, CarKind kind, const Vec3& color, bool burnt = false, float doorOpen = 0.f,
              float crumple = 0.f) {
    float L = 4.2f, W = 1.78f, hb = 0.72f, cabL = 2.1f, cabH = 0.58f, cabOff = -0.25f;
    switch (kind) {
        case CarKind::Hatch: L = 4.05f; cabL = 2.2f; cabOff = -0.45f; break;
        case CarKind::Sedan: L = 4.6f; cabL = 2.25f; cabOff = -0.15f; break;
        case CarKind::Kombi: L = 4.7f; cabL = 2.9f; cabOff = -0.55f; break;
        case CarKind::Small: L = 3.55f; W = 1.5f; hb = 0.62f; cabL = 1.75f; cabH = 0.55f; cabOff = -0.2f; break;
        case CarKind::Van: L = 4.9f; W = 1.9f; hb = 1.0f; cabL = 3.4f; cabH = 0.9f; cabOff = -0.55f; break;
    }
    const float clr = 0.28f; // ground clearance (wheel radius ~0.32)
    const float fz = L * 0.5f - crumple, rz = -L * 0.5f;
    const float hw = W * 0.5f;
    for (MB* m : {cm.paint, cm.glass, cm.dark, cm.chrome, cm.head, cm.tail}) m->xf = xf;
    const Vec3 paintC = burnt ? Vec3{0.07f, 0.06f, 0.055f} : color;
    // lower body: slightly tapered nose, crumpled front when crashed
    {
        const float y0 = clr, y1 = clr + hb;
        const Vec3 c[8] = {{-hw, y0, rz}, {hw, y0, rz}, {hw, y0, fz}, {-hw, y0, fz},
                           {-hw, y1, rz + 0.08f}, {hw, y1, rz + 0.08f}, {hw * 0.97f, y1 - 0.12f - crumple * 0.3f, fz - 0.15f},
                           {-hw * 0.97f, y1 - 0.12f - crumple * 0.3f, fz - 0.15f}};
        cm.paint->hexa(c, paintC);
    }
    // cabin: glass greenhouse with a painted roof slab on top
    {
        const float y0 = clr + hb, y1 = y0 + cabH;
        const float c0 = cabOff - cabL * 0.5f, c1 = cabOff + cabL * 0.5f;
        const float tw = hw * 0.86f;
        const bool square = kind == CarKind::Kombi || kind == CarKind::Van;
        const Vec3 c[8] = {{-hw * 0.95f, y0, c0}, {hw * 0.95f, y0, c0}, {hw * 0.95f, y0, c1}, {-hw * 0.95f, y0, c1},
                           {-tw, y1, c0 + (square ? 0.08f : 0.35f)}, {tw, y1, c0 + (square ? 0.08f : 0.35f)},
                           {tw, y1, c1 - 0.6f}, {-tw, y1, c1 - 0.6f}};
        if (burnt) cm.dark->hexa(c, {0.03f, 0.03f, 0.03f});
        else cm.glass->hexa(c, {0.6f, 0.65f, 0.7f});
        cm.paint->box({0.f, y1 + 0.025f, (c0 + (square ? 0.08f : 0.35f) + c1 - 0.6f) * 0.5f},
                      {tw + 0.02f, 0.03f, (c1 - 0.6f - c0 - (square ? 0.08f : 0.35f)) * 0.5f + 0.03f}, paintC);
        // B pillars
        cm.paint->box({hw * 0.9f, (y0 + y1) * 0.5f, cabOff}, {0.05f, cabH * 0.5f, 0.06f}, paintC);
        cm.paint->box({-hw * 0.9f, (y0 + y1) * 0.5f, cabOff}, {0.05f, cabH * 0.5f, 0.06f}, paintC);
        if (doorOpen > 0.f) { // driver door swung open (left side, hinge at the front edge)
            MB* m = cm.paint;
            const Mat4 keep = m->xf;
            const float hz = cabOff + 0.35f;
            m->xf = xf * fm::translate({-hw, 0.f, hz}) * fm::rotateY(-doorOpen) * fm::translate({hw, 0.f, -hz});
            m->box({-hw - 0.04f, clr + hb * 0.55f, hz - 0.55f}, {0.04f, hb * 0.45f, 0.55f}, paintC);
            m->xf = keep;
            cm.glass->xf = xf * fm::translate({-hw, 0.f, hz}) * fm::rotateY(-doorOpen) * fm::translate({hw, 0.f, -hz});
            cm.glass->box({-hw - 0.03f, clr + hb + 0.25f, hz - 0.5f}, {0.02f, 0.24f, 0.48f}, {0.6f, 0.65f, 0.7f});
            cm.glass->xf = xf;
        }
    }
    // bumpers, plates, lights, mirrors
    const Vec3 plastic{0.05f, 0.05f, 0.055f};
    cm.dark->box({0.f, clr + 0.12f, fz + 0.05f}, {hw * 0.98f, 0.11f, 0.08f}, plastic);
    cm.dark->box({0.f, clr + 0.12f, rz - 0.05f}, {hw * 0.98f, 0.11f, 0.08f}, plastic);
    cm.chrome->box({0.f, clr + 0.33f, fz + 0.01f}, {0.26f, 0.06f, 0.02f}, {0.85f, 0.85f, 0.85f});
    cm.chrome->box({0.f, clr + 0.33f, rz - 0.01f}, {0.26f, 0.06f, 0.02f}, {0.85f, 0.85f, 0.85f});
    if (!burnt) {
        for (float sx : {-1.f, 1.f}) {
            cm.head->box({sx * (hw - 0.25f), clr + hb - 0.2f - crumple * 0.3f, fz - 0.06f}, {0.17f, 0.06f, 0.06f}, {0.9f, 0.9f, 0.85f});
            cm.tail->box({sx * (hw - 0.18f), clr + hb - 0.15f, rz + 0.02f}, {0.13f, 0.07f, 0.04f}, {0.6f, 0.05f, 0.04f});
            cm.paint->box({sx * (hw + 0.08f), clr + hb + 0.12f, cabOff + cabL * 0.5f - 0.1f}, {0.07f, 0.05f, 0.04f}, paintC);
        }
    }
    // wheels
    const float wr = 0.32f;
    const float wz = L * 0.5f - 0.78f;
    for (float sx : {-1.f, 1.f})
        for (float sz : {-1.f, 1.f}) {
            const Vec3 c{sx * (hw - 0.12f), wr, sz * wz};
            if (burnt) {
                cm.dark->cyl(c - Vec3{0.1f, 0.f, 0.f}, c + Vec3{0.1f, 0.f, 0.f}, 0.22f, 0.22f, 10, {0.12f, 0.08f, 0.06f});
            } else {
                cm.dark->cyl(c - Vec3{0.11f, 0.f, 0.f}, c + Vec3{0.11f, 0.f, 0.f}, wr, wr, 14, {0.025f, 0.025f, 0.025f});
                cm.chrome->cyl(c + Vec3{sx * 0.1f, 0.f, 0.f}, c + Vec3{sx * 0.115f, 0.f, 0.f}, 0.19f, 0.19f, 12,
                               {0.55f, 0.56f, 0.58f});
            }
        }
    for (MB* m : {cm.paint, cm.glass, cm.dark, cm.chrome, cm.head, cm.tail}) m->xf = Mat4{};
}

// =========================================================================================
// Glass of a generated house split in two window groups (lit / dark at night)
// =========================================================================================
void splitGlass(const MD& g, unsigned seed, float litFraction, MD& lit, MD& dark) {
    auto copyTri = [&](MD& dst, unsigned a, unsigned b, unsigned c) {
        const unsigned o = static_cast<unsigned>(dst.vertices.size() / 11);
        for (unsigned i : {a, b, c})
            dst.vertices.insert(dst.vertices.end(), g.vertices.begin() + i * 11, g.vertices.begin() + i * 11 + 11);
        dst.indices.insert(dst.indices.end(), {o, o + 1, o + 2});
    };
    const std::size_t triCount = g.indices.empty() ? g.vertices.size() / 33 : g.indices.size() / 3;
    for (std::size_t t = 0; t < triCount; ++t) {
        unsigned i0, i1, i2;
        if (g.indices.empty()) { i0 = static_cast<unsigned>(3 * t); i1 = i0 + 1; i2 = i0 + 2; }
        else { i0 = g.indices[3 * t]; i1 = g.indices[3 * t + 1]; i2 = g.indices[3 * t + 2]; }
        const float cx = (g.vertices[i0 * 11] + g.vertices[i1 * 11] + g.vertices[i2 * 11]) / 3.f;
        const float cy = (g.vertices[i0 * 11 + 1] + g.vertices[i1 * 11 + 1] + g.vertices[i2 * 11 + 1]) / 3.f;
        const float cz = (g.vertices[i0 * 11 + 2] + g.vertices[i1 * 11 + 2] + g.vertices[i2 * 11 + 2]) / 3.f;
        // one bucket per window-sized cell: whole windows switch together
        const unsigned key = seed * 92821u + static_cast<unsigned>(std::floor(cy / 2.4f) + 50.f) * 7919u +
                             static_cast<unsigned>(std::floor(cx / 1.8f) + 50.f) * 104729u +
                             static_cast<unsigned>(std::floor(cz / 1.8f) + 50.f) * 1299709u;
        copyTri(hash01(key) < litFraction ? lit : dark, i0, i1, i2);
    }
}

void tintMesh(MD& m, const Vec3& c, float grime) {
    for (std::size_t i = 0; i + 10 < m.vertices.size(); i += 11) {
        const float y = m.vertices[i + 1];
        const float g = 1.f - grime * (1.f - sstep(0.f, 1.2f, y)); // splash grime near the ground
        m.vertices[i + 6] = c.x * g;
        m.vertices[i + 7] = c.y * g;
        m.vertices[i + 8] = c.z * g;
    }
}

struct Plant {
    fuhgl::render::Mesh branches, leaves;
    float height = 0.f;
};

} // namespace

int main(int argc, char** argv) {
    using namespace fuhglgraphics;
    const Args args = parseArgs(argc, argv);
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("fuhglgraphics_milmesgrund_demo", 64, 64)) {
        std::fprintf(stderr, "milmesgrund: no GL context (headless without EGL?)\n");
        return 2;
    }
    if (!fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "milmesgrund: context below GL 3.3\n");
        return 2;
    }
    const auto t0 = std::chrono::steady_clock::now();
    auto ms = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); };

    // --- weather + sun: Plauen lies at 50.5 deg N ----------------------------------------
    scene::Scene scene;
    scene::WeatherComponent& wcomp = scene.root().createChild("weather").attach<scene::WeatherComponent>();
    wcomp.system = weather::WeatherSystem(4711u);
    wcomp.system.setLatitudeDeg(50.5f);
    wcomp.system.setDayOfYear(args.doy);
    wcomp.system.setMoonPhase(0.5f); // full moon over the Vogtland
    // sunrise / sunset of the day (sun elevation crossing 0)
    float sunrise = 6.f, sunset = 18.f;
    for (float t = 3.f; t < 12.f; t += 0.01f) {
        wcomp.system.setTimeOfDay(t);
        if (wcomp.system.sunDirection().y > 0.f) { sunrise = t; break; }
    }
    for (float t = 21.f; t > 12.f; t -= 0.01f) {
        wcomp.system.setTimeOfDay(t);
        if (wcomp.system.sunDirection().y > 0.f) { sunset = t; break; }
    }
    // turn the scene so the street (local -Z) points to the sun shortly after sunrise
    wcomp.system.setTimeOfDay(sunrise + 0.6f);
    const Vec3 sr = wcomp.system.sunDirection();
    const float worldYaw = std::atan2(-sr.x, -sr.z);
    const fm::Quat worldRot = fm::fromAxisAngle(worldYaw, {0.f, 1.f, 0.f});
    const fm::Mat3 R = fm::toMat3(worldRot);
    auto toWorld = [&](const Vec3& p) { return R * p; };
    std::fprintf(stderr, "milmesgrund: day %d, sunrise %.2f h, sunset %.2f h, scene yaw %.1f deg\n", args.doy, sunrise,
                 sunset, worldYaw * 57.2958f);

    scene::Node& world = scene.root().createChild("am_milmesgrund");
    world.rotation = worldRot;

    std::vector<std::unique_ptr<fuhgl::render::Mesh>> arena;
    auto upMesh = [&](const MD& md) {
        arena.push_back(std::make_unique<fuhgl::render::Mesh>());
        arena.back()->setMeshData(md);
        return arena.back().get();
    };
    auto addNode = [&](const std::string& name, const MD& md, float rough, std::uint32_t mat, bool shadow = true,
                       const Vec3& albedo = {1.f, 1.f, 1.f}) -> scene::MeshEntry* {
        if (md.vertices.empty()) return nullptr;
        scene::Node& n = world.createChild(name);
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(upMesh(md));
        e.roughness = rough;
        e.materialId = mat;
        e.castShadow = shadow;
        e.albedo = albedo;
        return &e;
    };

    std::mt19937 rng(1923u); // Plauen: Milmesgrund allotments, founded in the twenties (we pretend)
    std::uniform_real_distribution<float> uni(0.f, 1.f);
    Land L;

    // --- building sites (pads) ---------------------------------------------------------------
    struct HouseSite { float u, v, w, d; bool left; int floors; unsigned seed; Vec3 color; float yaw; float y; };
    std::vector<HouseSite> sites;
    {
        const Vec3 palette[] = {{0.86f, 0.80f, 0.66f}, {0.78f, 0.76f, 0.72f}, {0.88f, 0.84f, 0.70f}, {0.74f, 0.80f, 0.72f},
                                {0.86f, 0.74f, 0.66f}, {0.70f, 0.70f, 0.70f}, {0.90f, 0.86f, 0.78f}, {0.80f, 0.70f, 0.56f}};
        const float leftV[] = {34.f, 14.f, -6.f, -28.f, -50.f, -72.f, -95.f, -118.f, -142.f, -166.f, -192.f};
        int k = 0;
        for (float v : leftV) {
            HouseSite s{-15.5f - 2.f * hash01(k * 31u + 5u), v, 9.f + 2.f * hash01(k * 7u + 1u), 8.f + 1.5f * hash01(k * 13u + 2u),
                        true, 1 + (k % 3 != 1 ? 1 : 0), 500u + 17u * k, palette[k % 8], 0.f, 0.f};
            sites.push_back(s);
            ++k;
        }
        const float rightV[] = {34.f, 13.f, -172.f, -196.f};
        for (float v : rightV) {
            HouseSite s{15.5f + 1.5f * hash01(k * 3u), v, 9.5f, 8.5f, false, 2, 500u + 17u * k, palette[k % 8], 0.f, 0.f};
            sites.push_back(s);
            ++k;
        }
        for (HouseSite& s : sites) {
            const float hu0 = s.u - s.d * 0.5f - 1.f, hu1 = s.u + s.d * 0.5f + 1.f;
            const float hv0 = s.v + s.w * 0.5f + 1.f, hv1 = s.v - s.w * 0.5f - 1.f;
            s.y = L.raw(s.u + (s.left ? 2.f : -2.f), s.v) + 0.05f;
            L.pads.push_back({hu0, hu1, hv0, hv1, s.y});
            // the front door faces the street
            const float sy = streetYaw(s.v);
            s.yaw = (s.left ? 1.5707963f : -1.5707963f) + sy;
        }
    }

    // --- terrain ----------------------------------------------------------------------------
    auto inGarden = [&](float u, float v) { return u > kGardenU0 && u < kGardenU1 && v < kGardenV0 && v > kGardenV1; };
    {
        const float x0 = -150.f, x1 = 190.f, z0 = -420.f, z1 = 70.f;
        const int nx = 340, nz = 490;
        MD d;
        std::vector<float> hs(static_cast<std::size_t>(nx + 1) * (nz + 1));
        for (int j = 0; j <= nz; ++j)
            for (int i = 0; i <= nx; ++i)
                hs[static_cast<std::size_t>(j) * (nx + 1) + i] = L.height(x0 + (x1 - x0) * i / nx, z0 + (z1 - z0) * j / nz);
        const float dx = (x1 - x0) / nx, dz = (z1 - z0) / nz;
        auto H = [&](int i, int j) {
            return hs[static_cast<std::size_t>(std::clamp(j, 0, nz)) * (nx + 1) + std::clamp(i, 0, nx)];
        };
        const fm::Noise cn(41u);
        for (int j = 0; j <= nz; ++j)
            for (int i = 0; i <= nx; ++i) {
                const float x = x0 + dx * i, z = z0 + dz * j, h = H(i, j);
                const Vec3 n = fm::normalize(Vec3{(H(i - 1, j) - H(i + 1, j)) / (2.f * dx), 1.f, (H(i, j - 1) - H(i, j + 1)) / (2.f * dz)});
                const float u = x - streetX(z), v = z;
                const float k1 = cn.fbm3(x * 0.05f, 0.f, z * 0.05f, 3), k2 = cn.fbm3(x * 0.3f, 2.f, z * 0.3f, 2);
                // autumn lawn: green with straw and fallen leaves
                Vec3 c = mix(Vec3{0.16f, 0.24f, 0.07f}, Vec3{0.32f, 0.30f, 0.12f}, sstep(-0.25f, 0.35f, k1));
                c = mix(c, Vec3{0.38f, 0.20f, 0.06f}, 0.35f * sstep(0.15f, 0.45f, k2)); // leaf litter
                c = c * (0.85f + 0.3f * k2);
                if (std::fabs(u) < 6.f) c = Vec3{0.2f, 0.19f, 0.17f};
                // allotments: gravel main path, soil beds, trampled lawn
                if (inGarden(u, v)) {
                    if (std::fabs(u - kPathU) < 1.4f) c = Vec3{0.42f, 0.39f, 0.34f} * (0.85f + 0.25f * k2);
                    const float pv = std::fmod(-v + 1000.f, 14.f), pu = u < kPathU ? kPathU - u : u - kPathU;
                    if (pu > 4.5f && pu < 11.f && pv > 6.f && pv < 12.f && std::fmod(pv, 1.2f) < 0.8f)
                        c = Vec3{0.17f, 0.11f, 0.07f} * (0.8f + 0.3f * k2);
                }
                if (std::fabs(v + 14.f) < 1.1f && u > 5.6f && u < kPathU) c = Vec3{0.42f, 0.39f, 0.34f}; // garden access path
                // brook: wet mud banks
                const float db = std::fabs(u - kBrookU - 2.f * std::sin(v * 0.05f));
                c = mix(c, Vec3{0.12f, 0.10f, 0.08f}, 1.f - sstep(1.5f, 4.5f, db));
                // driveways of the houses
                for (const HouseSite& s : sites) {
                    const float side = s.left ? 1.f : -1.f;
                    const float du = (u - s.u) * side;
                    if (du > 0.f && du < std::fabs(s.u) - 5.4f && std::fabs(v - (s.v + s.w * 0.5f + 2.2f)) < 1.4f)
                        c = Vec3{0.36f, 0.35f, 0.34f} * (0.9f + 0.15f * k2);
                }
                // forest floor on the slopes
                if (u > kBrookU + 4.f || u < -34.f) c = mix(c, Vec3{0.20f, 0.13f, 0.07f}, 0.7f);
                c = mix(c, Vec3{0.35f, 0.33f, 0.30f}, (1.f - sstep(0.55f, 0.8f, n.y)) * 0.6f); // steep: rock
                d.vertices.insert(d.vertices.end(), {x, h, z, n.x, n.y, n.z, c.x, c.y, c.z, x * 0.2f, z * 0.2f});
            }
        for (int j = 0; j < nz; ++j)
            for (int i = 0; i < nx; ++i) {
                const unsigned a = static_cast<unsigned>(j * (nx + 1) + i), b = a + 1, c = a + nx + 1, e = c + 1;
                d.indices.insert(d.indices.end(), {a, c, b, b, c, e});
            }
        addNode("terrain", d, 0.95f, 1, true);
    }
    std::fprintf(stderr, "milmesgrund: terrain %.0f ms\n", ms());

    // --- street: asphalt, gutters, curbs, sidewalks ------------------------------------------
    MB road, walk, paint, props, metal, glass, darkM, chrome, foliage, blood, water, wood;
    MB lampGlow, laubeGlow, headL, tailL, hazard, policeBlue, signStreet, signKgv, signBus, charred;
    {
        const fm::Noise an(77u);
        struct Prof { float u, y; int kind; }; // kind 0 road, 1 curb, 2 sidewalk, 3 verge
        std::vector<Prof> prof = {{-5.8f, 0.10f, 3}, {-5.4f, 0.14f, 2}, {-3.22f, 0.14f, 2}, {-3.1f, 0.14f, 1},
                                  {-3.1f, 0.0f, 0}};
        for (float u = -2.6f; u < 2.7f; u += 0.5f) prof.push_back({u, 0.f, 0});
        for (const Prof& p : std::vector<Prof>{{3.1f, 0.f, 0}, {3.1f, 0.14f, 1}, {3.22f, 0.14f, 2}, {5.4f, 0.14f, 2}, {5.8f, 0.10f, 3}})
            prof.push_back(p);
        auto color = [&](const Prof& p, float v) {
            const float x = p.u, n1 = an.fbm3(x * 0.6f, 0.f, v * 0.6f, 3), n2 = an.fbm3(x * 3.f, 1.f, v * 3.f, 2);
            if (p.kind == 0) {
                Vec3 c = Vec3{0.085f, 0.085f, 0.09f} * (0.85f + 0.35f * n1 + 0.15f * n2);
                const float wheel = 1.f - sstep(0.25f, 0.6f, std::fabs(std::fabs(x) - 1.45f)); // polished wheel tracks
                c = c * (1.f + 0.18f * wheel);
                if (an.fbm3(x * 0.15f, 7.f, v * 0.15f, 2) > 0.32f) c = c * 0.7f;               // repair patches
                const float crack = std::fabs(an.fbm3(x * 0.9f, 3.f, v * 0.9f, 3));
                if (crack < 0.025f) c = c * 0.45f;                                              // cracks
                if (std::fabs(x) > 2.75f) c = c * 0.8f;                                         // gutter grime
                return c;
            }
            if (p.kind == 1) return Vec3{0.52f, 0.51f, 0.49f} * (0.85f + 0.2f * n2);
            if (p.kind == 2) {
                const float seam = std::fmod(std::fabs(v) + 100.f, 0.75f) < 0.06f ? 0.75f : 1.f;
                return Vec3{0.43f, 0.41f, 0.39f} * (0.8f + 0.25f * n1) * seam;
            }
            return Vec3{0.22f, 0.24f, 0.10f};
        };
        const float vStep = 0.5f;
        const int rows = static_cast<int>((70.f + 300.f) / vStep);
        const int cols = static_cast<int>(prof.size());
        for (int r = 0; r <= rows; ++r) {
            const float v = 70.f - r * vStep;
            for (int c = 0; c < cols; ++c) {
                const Prof& p = prof[c];
                const Vec3 pos = S(p.u, v, p.y);
                const Vec3 col = color(p, v);
                MB& dst = p.kind == 0 ? road : walk;
                (void)dst;
                road.d.vertices.insert(road.d.vertices.end(), {pos.x, pos.y, pos.z, 0.f, 1.f, 0.f, col.x, col.y, col.z, p.u * 0.5f, v * 0.5f});
            }
        }
        // indices + per-face normals (vertical curb faces get side normals by duplicating)
        MD rd;
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c + 1 < cols; ++c) {
                const float* a = &road.d.vertices[(static_cast<std::size_t>(r) * cols + c) * 11];
                const float* b = &road.d.vertices[(static_cast<std::size_t>(r) * cols + c + 1) * 11];
                const float* e = &road.d.vertices[(static_cast<std::size_t>(r + 1) * cols + c) * 11];
                const float* f = &road.d.vertices[(static_cast<std::size_t>(r + 1) * cols + c + 1) * 11];
                const Vec3 pa{a[0], a[1], a[2]}, pb{b[0], b[1], b[2]}, pe{e[0], e[1], e[2]};
                Vec3 n = fm::cross(pe - pa, pb - pa);
                if (fm::length(n) < 1e-6f) continue;
                n = fm::normalize(n);
                if (n.y < -0.01f) n = n * -1.f;
                const unsigned o = static_cast<unsigned>(rd.vertices.size() / 11);
                for (const float* q : {a, b, f, e})
                    rd.vertices.insert(rd.vertices.end(), {q[0], q[1], q[2], n.x, n.y, n.z, q[6], q[7], q[8], q[9], q[10]});
                // winding so the face is front-facing along n
                const Vec3 cr = fm::cross(pb - pa, Vec3{f[0], f[1], f[2]} - pa);
                if (fm::dot(cr, n) >= 0.f) rd.indices.insert(rd.indices.end(), {o, o + 1, o + 2, o, o + 2, o + 3});
                else rd.indices.insert(rd.indices.end(), {o, o + 2, o + 1, o, o + 3, o + 2});
            }
        road.d = MD{};
        addNode("street", rd, 0.75f, 3, false);
        // crosswalk at the bus stop, manholes, storm drains
        for (int s = 0; s < 7; ++s) {
            const float u = -2.55f + s * 0.85f;
            for (float v = -17.6f; v > -21.5f; v -= 0.5f) {
                const Vec3 a = S(u, v, 0.012f), b = S(u + 0.45f, v, 0.012f), c = S(u + 0.45f, v - 0.5f, 0.012f), e = S(u, v - 0.5f, 0.012f);
                paint.quad(a, e, c, b, Vec3{0.78f, 0.78f, 0.74f} * (0.8f + 0.2f * hash01(s * 41u + static_cast<unsigned>(-v * 4.f))));
            }
        }
        for (float v = 8.f; v > -260.f; v -= 37.f) {
            const Vec3 c = S(0.6f, v, 0.008f);
            darkM.cyl(c, c + Vec3{0.f, 0.01f, 0.f}, 0.32f, 0.32f, 16, {0.05f, 0.05f, 0.05f});
        }
        for (float v = 2.f; v > -260.f; v -= 24.f)
            for (float sx : {-1.f, 1.f}) {
                const Vec3 c = S(sx * 2.85f, v, 0.006f);
                darkM.box(c, {0.2f, 0.01f, 0.32f}, {0.04f, 0.04f, 0.045f});
            }
    }

    // --- street lamps --------------------------------------------------------------------------
    struct Lamp { Vec3 pos; bool broken; float flicker; };
    std::vector<Lamp> lamps;
    {
        int k = 0;
        for (float v = 26.f; v > -250.f; v -= 23.f, ++k) {
            const float side = (k % 2 == 0) ? 1.f : -1.f;
            const bool crashed = side > 0.f && std::fabs(v - (-43.f)) < 6.f;
            const float u = side * 5.05f;
            const Vec3 b = S(u, v, 0.14f);
            const float tilt = crashed ? 0.32f : 0.f;
            const float yaw = streetYaw(v) + (side > 0.f ? 0.f : 3.1415926f);
            for (MB* m : {&metal, &lampGlow}) m->xf = placeXf(b, yaw, 0.f, side * tilt);
            const Vec3 pole{0.35f, 0.37f, 0.38f};
            metal.cyl({0.f, 0.f, 0.f}, {0.f, 0.6f, 0.f}, 0.12f, 0.1f, 10, pole);
            metal.cyl({0.f, 0.6f, 0.f}, {0.f, 6.2f, 0.f}, 0.075f, 0.055f, 10, pole);
            metal.cyl({0.f, 6.1f, 0.f}, {-1.3f, 6.35f, 0.f}, 0.045f, 0.04f, 8, pole); // arm over the road
            metal.box({-1.55f, 6.33f, 0.f}, {0.36f, 0.07f, 0.16f}, {0.25f, 0.26f, 0.27f});
            if (!crashed) lampGlow.box({-1.55f, 6.255f, 0.f}, {0.3f, 0.012f, 0.12f}, {1.f, 1.f, 1.f});
            for (MB* m : {&metal, &lampGlow}) m->xf = Mat4{};
            const Vec3 head = b + Vec3{std::cos(yaw) * -1.55f, 6.0f, -std::sin(yaw) * -1.55f};
            lamps.push_back({head, crashed, (k == 7) ? 0.25f : 1.f});
        }
    }

    // --- signs: street name, allotment gate, bus stop -------------------------------------------
    std::vector<std::unique_ptr<fuhgl::Texture>> textures;
    textures.push_back(upload(textImage("Am Milmesgrund", 6, {0.95f, 0.95f, 0.93f}, {0.05f, 0.05f, 0.05f}, 3, 12)));
    textures.push_back(upload(textImage("KGV Milmesgrund e.V.", 5, {0.30f, 0.18f, 0.09f}, {0.93f, 0.88f, 0.70f}, 4, 10)));
    textures.push_back(upload(busStopImage()));
    {
        // street-name sign at the corner, facing the camera (+z) and the valley (-z)
        const Vec3 b = S(-5.15f, 22.f, 0.14f);
        metal.cyl(b, b + Vec3{0.f, 2.9f, 0.f}, 0.04f, 0.04f, 8, {0.5f, 0.5f, 0.52f});
        const float w = 0.62f, h = 0.13f;
        const Vec3 c = b + Vec3{0.62f, 2.65f, 0.f};
        const Vec3 uvF[3] = {{0.f, 1.f, 1.f}, {1.f, 1.f, 0.f}, {0.f, 0.f, 0.f}};
        const Vec3 uvB[3] = {{1.f, 1.f, 0.f}, {1.f, 0.f, 0.f}, {1.f, 0.f, 0.f}};
        const Vec3 a0 = c + Vec3{-w, -h, 0.012f}, a1 = c + Vec3{w, -h, 0.012f}, a2 = c + Vec3{w, h, 0.012f}, a3 = c + Vec3{-w, h, 0.012f};
        signStreet.quad(a0, a1, a2, a3, {1.f, 1.f, 1.f}, uvF);
        const Vec3 b0 = c + Vec3{w, -h, -0.012f}, b1 = c + Vec3{-w, -h, -0.012f}, b2 = c + Vec3{-w, h, -0.012f}, b3 = c + Vec3{w, h, -0.012f};
        signStreet.quad(b0, b1, b2, b3, {1.f, 1.f, 1.f}, uvF);
        (void)uvB;
        metal.box(c, {w + 0.01f, h + 0.01f, 0.01f}, {0.85f, 0.85f, 0.85f});
    }
    {
        // allotment gate: two posts, a board with the club name, one wing hanging open
        const float gv = -14.f;
        const Vec3 p0 = P(L, kGardenU0 - 0.2f, gv + 1.6f), p1 = P(L, kGardenU0 - 0.2f, gv - 1.6f);
        wood.post(p0.x, p0.z, p0.y, p0.y + 2.7f, 0.08f, 0.08f, {0.28f, 0.18f, 0.1f});
        wood.post(p1.x, p1.z, p1.y, p1.y + 2.7f, 0.08f, 0.08f, {0.28f, 0.18f, 0.1f});
        const Vec3 c = (p0 + p1) * 0.5f + Vec3{-0.1f, 2.45f, 0.f};
        const float hw = 1.55f, hh = 0.2f;
        const Vec3 uv[3] = {{0.f, 1.f, 1.f}, {1.f, 1.f, 0.f}, {0.f, 0.f, 0.f}};
        // board faces the street (-x local)
        signKgv.quad(c + Vec3{-0.03f, -hh, hw}, c + Vec3{-0.03f, -hh, -hw}, c + Vec3{-0.03f, hh, -hw}, c + Vec3{-0.03f, hh, hw},
                     {1.f, 1.f, 1.f}, uv);
        wood.box(c + Vec3{0.02f, 0.f, 0.f}, {0.04f, hh + 0.04f, hw + 0.06f}, {0.25f, 0.16f, 0.09f});
        wood.xf = placeXf(p0 + Vec3{0.f, 0.f, -0.1f}, -1.2f);
        for (int s = 0; s < 9; ++s) wood.post(0.f, -0.08f - s * 0.16f, 0.05f, 1.15f, 0.03f, 0.05f, {0.45f, 0.36f, 0.25f});
        wood.box({0.f, 0.35f, -0.75f}, {0.025f, 0.04f, 0.75f}, {0.45f, 0.36f, 0.25f});
        wood.box({0.f, 0.95f, -0.75f}, {0.025f, 0.04f, 0.75f}, {0.45f, 0.36f, 0.25f});
        wood.xf = Mat4{};
    }
    {
        // bus stop on the right sidewalk: shelter, bench, bin, round "H" sign
        const float bv = -24.f;
        const float yaw = streetYaw(bv);
        const Vec3 b = S(4.75f, bv, 0.14f);
        for (MB* m : {&metal, &glass, &wood, &signBus, &props}) m->xf = placeXf(b, yaw);
        for (float z : {-1.9f, 1.9f})
            for (float x : {-0.55f, 0.55f}) metal.post(x, z, 0.f, 2.35f, 0.04f, 0.04f, {0.3f, 0.32f, 0.33f});
        metal.box({0.f, 2.4f, 0.f}, {0.75f, 0.05f, 2.05f}, {0.32f, 0.34f, 0.35f});
        glass.box({0.56f, 1.25f, 0.f}, {0.012f, 1.05f, 1.88f}, {0.7f, 0.75f, 0.78f});
        glass.box({0.f, 1.25f, 1.9f}, {0.55f, 1.05f, 0.012f}, {0.7f, 0.75f, 0.78f});
        wood.box({0.32f, 0.47f, 0.f}, {0.2f, 0.03f, 1.2f}, {0.4f, 0.26f, 0.14f});
        metal.post(0.32f, -1.1f, 0.f, 0.45f, 0.03f, 0.03f, {0.2f, 0.2f, 0.2f});
        metal.post(0.32f, 1.1f, 0.f, 0.45f, 0.03f, 0.03f, {0.2f, 0.2f, 0.2f});
        metal.cyl({0.2f, 0.f, -2.6f}, {0.2f, 0.8f, -2.6f}, 0.22f, 0.24f, 12, {0.12f, 0.3f, 0.2f}); // bin
        metal.cyl({-0.5f, 0.f, -2.4f}, {-0.5f, 2.65f, -2.4f}, 0.035f, 0.035f, 8, {0.55f, 0.55f, 0.55f});
        signBus.disc({-0.5f, 2.85f, -2.34f}, {0.f, 0.f, 1.f}, {0.f, 1.f, 0.f}, 0.24f, 24, {1.f, 1.f, 1.f});
        signBus.disc({-0.5f, 2.85f, -2.46f}, {0.f, 0.f, -1.f}, {0.f, 1.f, 0.f}, 0.24f, 24, {1.f, 1.f, 1.f});
        metal.box({-0.5f, 2.2f, -2.4f}, {0.22f, 0.15f, 0.02f}, {0.9f, 0.9f, 0.88f}); // timetable
        for (MB* m : {&metal, &glass, &wood, &signBus, &props}) m->xf = Mat4{};
    }

    // --- houses (HouseGenerator, modern era) -----------------------------------------------------
    struct HouseParts { MD walls, details, roof, doors, litGlass, darkGlass; };
    std::vector<scene::MeshEntry*> litWindows;
    {
        pg::HouseGenerator hg;
        pg::BuildingContext ctx;
        ctx.temperature = 0.35f;
        ctx.precipitation = 0.6f;
        ctx.humidity = 0.55f;
        ctx.wealth = 0.45f;
        ctx.density = 0.25f;
        ctx.era = pg::Era::Modern;
        int idx = 0;
        for (const HouseSite& s : sites) {
            pg::HouseGenerator::Params hp = pg::HouseGenerator::randomParams(pg::HouseStyle::Town, 12.f, s.seed, ctx);
            hp.width = s.w;
            hp.depth = s.d;
            hp.floors = s.floors;
            hp.interior = false;
            hp.facade = idx % 4 == 3 ? pg::FacadeMaterial::Brick : pg::FacadeMaterial::Plaster;
            pg::HouseMesh hm = hg.generate(hp);
            tintMesh(hm.walls, hp.facade == pg::FacadeMaterial::Brick ? Vec3{0.52f, 0.27f, 0.2f} : s.color, 0.25f);
            tintMesh(hm.roof, idx % 3 == 0 ? Vec3{0.22f, 0.23f, 0.25f} : Vec3{0.42f, 0.18f, 0.12f}, 0.f);
            tintMesh(hm.doors, {0.32f, 0.22f, 0.14f}, 0.f);
            MD lit, dark;
            splitGlass(hm.glass, s.seed, 0.45f, lit, dark);
            scene::Node& n = world.createChild("house" + std::to_string(idx));
            n.translation = S(s.u, s.v) + Vec3{0.f, s.y - streetY(s.v) - 0.15f, 0.f};
            n.rotation = fm::fromAxisAngle(s.yaw, {0.f, 1.f, 0.f});
            auto& mc = n.attach<scene::MeshComponent>();
            auto add = [&](const MD& md, float rough, std::uint32_t mat) -> scene::MeshEntry* {
                if (md.vertices.empty()) return nullptr;
                scene::MeshEntry& e = mc.addMesh(upMesh(md));
                e.roughness = rough;
                e.materialId = mat;
                return &e;
            };
            add(hm.walls, 0.85f, 5);
            add(hm.details, 0.7f, 8);
            add(hm.roof, 0.6f, 6);
            add(hm.doors, 0.6f, 8);
            for (int g = 0; g < 2; ++g)
                if (scene::MeshEntry* e = add(g ? lit : dark, 0.05f, 9)) {
                    e->albedo = {0.45f, 0.5f, 0.55f};
                    e->metallic = 0.6f;
                    e->castShadow = false;
                    if (g) litWindows.push_back(e);
                }
            ++idx;
        }
        // Plattenbau blocks on the far hill (WBS 70 style: long, five storeys, flat roof)
        for (int b = 0; b < 4; ++b) {
            pg::HouseGenerator::Params hp = pg::HouseGenerator::randomParams(pg::HouseStyle::Highrise, 30.f, 900u + b, ctx);
            hp.width = 42.f + 8.f * b;
            hp.depth = 12.f;
            hp.floors = 5 + (b % 2) * 1;
            hp.interior = false;
            pg::HouseMesh hm = hg.generate(hp);
            tintMesh(hm.walls, b % 2 ? Vec3{0.80f, 0.78f, 0.72f} : Vec3{0.72f, 0.74f, 0.76f}, 0.1f);
            MD lit, dark;
            splitGlass(hm.glass, 77u + b, 0.35f, lit, dark);
            const float u = -70.f + 48.f * b, v = -330.f - 14.f * (b % 2);
            scene::Node& n = world.createChild("platte" + std::to_string(b));
            n.translation = {u + streetX(v), L.height(u + streetX(v), v) - 0.5f, v};
            n.rotation = fm::fromAxisAngle(0.15f * (b - 1.5f), {0.f, 1.f, 0.f});
            auto& mc = n.attach<scene::MeshComponent>();
            for (const MD* md : {&hm.walls, &hm.details, &hm.roof, &hm.doors}) {
                if (md->vertices.empty()) continue;
                scene::MeshEntry& e = mc.addMesh(upMesh(*md));
                e.roughness = 0.85f;
                e.materialId = 5;
            }
            for (int g = 0; g < 2; ++g) {
                const MD& md = g ? lit : dark;
                if (md.vertices.empty()) continue;
                scene::MeshEntry& e = mc.addMesh(upMesh(md));
                e.albedo = {0.4f, 0.45f, 0.5f};
                e.roughness = 0.08f;
                e.metallic = 0.5f;
                e.castShadow = false;
                e.materialId = 9;
                if (g) litWindows.push_back(&e);
            }
        }
    }
    std::fprintf(stderr, "milmesgrund: %zu houses + 4 blocks %.0f ms\n", sites.size(), ms());

    // --- front gardens: hedges, garden walls, wheelie bins, mailboxes ----------------------------
    std::vector<std::unique_ptr<pg::ModernPropData>> bins;
    MD binMesh;
    {
        pg::ModernPropParams bp;
        bp.kind = pg::ModernPropKind::WheelieBin;
        bp.seed = 3;
        bp.wear = 0.5f;
        pg::ModernPropData pd;
        if (pg::generateModernProp(bp, pd)) pg::bakeProp(pd, 0, binMesh);
    }
    MB binsGrey, binsBlue, binsYellow, binsBrown;
    std::vector<Mat4> hedgeXf; // shrub instances (scale = height in m) that dress the hedge cores
    auto pushHedge = [&](const Vec3& p, float height) {
        for (int k = 0; k < 2; ++k) {
            const float s = height * (0.6f + 0.15f * uni(rng));
            hedgeXf.push_back(fm::translate(p + Vec3{0.12f * (uni(rng) - 0.5f), 0.f, k ? 0.32f : -0.32f}) *
                              fm::rotateY(uni(rng) * 6.28f) * fm::scale({s, s, s}));
        }
        const float s = height * 0.45f;
        hedgeXf.push_back(fm::translate(p + Vec3{0.f, height * 0.55f, 0.f}) * fm::rotateY(uni(rng) * 6.28f) * fm::scale({s, s, s}));
    };
    for (const HouseSite& s : sites) {
        const float side = s.left ? -1.f : 1.f; // side of the street
        const float uf = side * 6.1f;           // property line just behind the sidewalk
        // hedge along the property line, with a gap for the driveway / path
        for (float v = s.v + s.w * 0.5f + 4.f; v > s.v - s.w * 0.5f - 4.f; v -= 1.2f) {
            if (std::fabs(v - (s.v + s.w * 0.5f + 2.2f)) < 1.8f) continue;
            if (std::fabs(v - s.v) < 0.9f) continue; // garden path to the door
            const Vec3 p = P(L, uf + side * 0.3f, v);
            const float hh = 0.55f + 0.25f * hash01(static_cast<unsigned>(v * 10.f) + 3u);
            foliage.box(p + Vec3{0.f, hh * 0.85f, 0.f}, {0.3f, hh * 0.85f, 0.62f}, Vec3{0.07f, 0.13f, 0.04f});
            pushHedge(p, hh * 2.f);
        }
        // bins on the sidewalk edge: waste collection day
        const int nb = 2 + static_cast<int>(hash01(s.seed) * 2.f);
        for (int b = 0; b < nb; ++b) {
            const float v = s.v + s.w * 0.5f + 0.2f - b * 0.75f;
            const bool fallen = hash01(s.seed * 3u + b) < 0.25f;
            const Vec3 p = S(side * 4.9f, v, 0.14f);
            MB* dst = b == 0 ? &binsGrey : b == 1 ? &binsBlue : b == 2 ? &binsYellow : &binsBrown;
            dst->xf = fallen ? placeXf(p + Vec3{0.f, 0.32f, 0.f}, uni(rng) * 6.28f, 1.5707f) : placeXf(p, (s.left ? 1.57f : -1.57f) + 0.3f * (uni(rng) - 0.5f));
            dst->append(binMesh);
            dst->xf = Mat4{};
        }
        // mailbox at the garden gate
        const Vec3 mb = P(L, uf, s.v + 0.9f);
        metal.post(mb.x, mb.z, mb.y, mb.y + 1.0f, 0.03f, 0.03f, {0.2f, 0.2f, 0.2f});
        metal.box(mb + Vec3{0.f, 1.12f, 0.f}, {0.18f, 0.14f, 0.12f}, s.left ? Vec3{0.45f, 0.46f, 0.48f} : Vec3{0.12f, 0.22f, 0.12f});
    }

    // --- allotment gardens "Milmesgrund" ------------------------------------------------------------
    struct Shed { Vec3 window; bool lit; };
    std::vector<Shed> sheds;
    std::vector<Vec3> fruitTrees;
    {
        // tall hedge along the street, broken by the gate
        for (float v = kGardenV0 + 6.f; v > kGardenV1; v -= 1.3f) {
            if (std::fabs(v + 14.f) < 1.8f) continue;
            const Vec3 p = P(L, kGardenU0 + 0.3f, v);
            const float hh = 0.85f + 0.2f * hash01(static_cast<unsigned>(-v * 13.f));
            foliage.box(p + Vec3{0.f, hh * 0.9f, 0.f}, {0.38f, hh * 0.9f, 0.68f}, Vec3{0.06f, 0.12f, 0.035f});
            pushHedge(p, hh * 2.f);
        }
        const Vec3 shedColors[] = {{0.25f, 0.38f, 0.22f}, {0.45f, 0.30f, 0.18f}, {0.80f, 0.80f, 0.76f}, {0.35f, 0.42f, 0.55f},
                                   {0.60f, 0.25f, 0.18f}, {0.55f, 0.50f, 0.32f}};
        int parcel = 0;
        for (int row = 0; row < 2; ++row)
            for (float pv = kGardenV0; pv - 14.f >= kGardenV1; pv -= 14.f, ++parcel) {
                const float u0 = row == 0 ? kGardenU0 + 0.8f : kPathU + 1.4f, u1 = row == 0 ? kPathU - 1.4f : kGardenU1;
                const float v0 = pv, v1 = pv - 14.f;
                const unsigned ps = 3000u + parcel * 101u;
                // picket fence toward the path, wire fence + posts on the other sides
                const float fu = row == 0 ? u1 : u0;
                for (float v = v0 - 0.2f; v > v1; v -= 0.16f) {
                    if (std::fabs(v - (v0 - 7.f)) < 0.6f) continue; // little gate
                    const Vec3 p = P(L, fu, v);
                    wood.post(p.x, p.z, p.y, p.y + 0.95f + 0.05f * std::sin(v * 40.f), 0.012f, 0.045f, {0.58f, 0.52f, 0.42f});
                }
                for (float v : {v0 - 0.1f, v1 + 0.1f})
                    for (float u = u0; u <= u1; u += 2.5f) {
                        const Vec3 p = P(L, u, v);
                        metal.post(p.x, p.z, p.y, p.y + 1.1f, 0.025f, 0.025f, {0.25f, 0.3f, 0.22f});
                    }
                // the shed (Laube): walls, gable roof, door, window, small veranda roof
                const float su = row == 0 ? u0 + 3.2f : u1 - 3.2f, sv = v0 - 3.5f;
                const Vec3 sp = P(L, su, sv);
                const float yaw = row == 0 ? 1.5707963f : -1.5707963f; // door faces the path
                const Vec3 wc = shedColors[parcel % 6] * (0.85f + 0.3f * hash01(ps));
                const bool ruined = hash01(ps + 9u) < 0.15f;
                for (MB* m : {&wood, &props, &glass, &laubeGlow}) m->xf = placeXf(sp, yaw);
                wood.box({0.f, 1.1f, 0.f}, {1.6f, 1.1f, 1.3f}, wc);                   // walls (x: width, z: depth)
                wood.box({0.f, 0.06f, 1.9f}, {1.6f, 0.06f, 0.6f}, {0.4f, 0.32f, 0.22f}); // deck
                {
                    const Vec3 roofC = ruined ? Vec3{0.1f, 0.09f, 0.08f} : Vec3{0.12f, 0.12f, 0.13f};
                    const float y0 = 2.2f, y1 = 2.85f;
                    for (float sz : {-1.f, 1.f}) {
                        const Vec3 c[8] = {{-1.85f, y0, sz * 1.65f}, {1.85f, y0, sz * 1.65f}, {1.85f, y0 + 0.08f, sz * 1.65f},
                                           {-1.85f, y0 + 0.08f, sz * 1.65f}, {-1.85f, y1, 0.f}, {1.85f, y1, 0.f},
                                           {1.85f, y1 + 0.08f, 0.f}, {-1.85f, y1 + 0.08f, 0.f}};
                        const Vec3 q[8] = {c[0], c[1], c[5], c[4], c[3], c[2], c[6], c[7]};
                        props.hexa(q, roofC);
                    }
                    // gable triangles
                    for (float sx : {-1.6f, 1.6f}) {
                        const unsigned o = wood.base();
                        const Vec3 n{sx > 0.f ? 1.f : -1.f, 0.f, 0.f};
                        wood.vtx({sx, y0, -1.3f}, n, wc);
                        wood.vtx({sx, y0, 1.3f}, n, wc);
                        wood.vtx({sx, y1 - 0.05f, 0.f}, n, wc);
                        if (sx > 0.f) wood.d.indices.insert(wood.d.indices.end(), {o, o + 2, o + 1});
                        else wood.d.indices.insert(wood.d.indices.end(), {o, o + 1, o + 2});
                    }
                }
                wood.box({-0.7f, 0.95f, 1.31f}, {0.42f, 0.95f, 0.02f}, {0.3f, 0.2f, 0.12f}); // door
                const bool lit = !ruined && hash01(ps + 3u) < 0.45f;
                (lit ? laubeGlow : glass).box({0.55f, 1.35f, 1.31f}, {0.45f, 0.35f, 0.015f}, {0.8f, 0.8f, 0.8f});
                wood.box({0.55f, 1.35f, 1.33f}, {0.5f, 0.03f, 0.01f}, {0.85f, 0.85f, 0.8f});
                if (lit) sheds.push_back({sp + Vec3{0.f, 1.4f, 0.f} + toWorld({0.f, 0.f, 0.f}) * 0.f, true});
                props.cyl({1.95f, 0.f, -0.9f}, {1.95f, 0.95f, -0.9f}, 0.33f, 0.36f, 14, {0.15f, 0.3f, 0.16f}); // rain barrel
                for (MB* m : {&wood, &props, &glass, &laubeGlow}) m->xf = Mat4{};
                // raised beds, compost, greenhouse, gnomes, clothesline, fruit trees
                const float bu = row == 0 ? u0 + 8.5f : u1 - 8.5f;
                for (int b = 0; b < 2; ++b) {
                    const Vec3 p = P(L, bu, v0 - 6.f - b * 3.f);
                    wood.box(p + Vec3{0.f, 0.22f, 0.f}, {1.0f, 0.22f, 0.6f}, {0.38f, 0.26f, 0.15f});
                    props.box(p + Vec3{0.f, 0.45f, 0.f}, {0.92f, 0.02f, 0.52f}, {0.13f, 0.09f, 0.06f});
                    for (int c = 0; c < 4; ++c)
                        foliage.box(p + Vec3{-0.6f + 0.4f * c, 0.55f, 0.f}, {0.13f, 0.1f, 0.13f}, {0.25f, 0.4f, 0.1f}); // cabbages
                }
                if (hash01(ps + 5u) < 0.5f) { // greenhouse
                    const Vec3 p = P(L, row == 0 ? u1 - 3.f : u0 + 3.f, v1 + 3.f);
                    glass.box(p + Vec3{0.f, 1.0f, 0.f}, {1.2f, 1.0f, 1.6f}, {0.8f, 0.85f, 0.85f});
                    metal.box(p + Vec3{0.f, 2.02f, 0.f}, {1.22f, 0.03f, 1.62f}, {0.75f, 0.75f, 0.75f});
                } else { // compost bin
                    const Vec3 p = P(L, row == 0 ? u1 - 2.f : u0 + 2.f, v1 + 1.5f);
                    wood.box(p + Vec3{0.f, 0.45f, 0.f}, {0.6f, 0.45f, 0.6f}, {0.3f, 0.22f, 0.13f});
                }
                const int gnomes = static_cast<int>(hash01(ps + 7u) * 3.f);
                for (int g = 0; g < gnomes; ++g) {
                    const Vec3 p = P(L, su + (row == 0 ? 2.3f : -2.3f), sv - 1.f - g * 0.5f);
                    props.cyl(p, p + Vec3{0.f, 0.18f, 0.f}, 0.08f, 0.07f, 8, {0.2f, 0.35f, 0.6f});
                    props.cyl(p + Vec3{0.f, 0.18f, 0.f}, p + Vec3{0.f, 0.26f, 0.f}, 0.06f, 0.06f, 8, {0.9f, 0.7f, 0.55f});
                    props.cyl(p + Vec3{0.f, 0.25f, 0.f}, p + Vec3{0.f, 0.42f, 0.f}, 0.07f, 0.f, 8, {0.75f, 0.06f, 0.04f});
                }
                if (hash01(ps + 11u) < 0.6f) { // clothesline with a forgotten sheet
                    const Vec3 a = P(L, bu, v0 - 1.f), b = P(L, bu, v1 + 1.f);
                    metal.post(a.x, a.z, a.y, a.y + 1.9f, 0.03f, 0.03f, {0.5f, 0.5f, 0.5f});
                    metal.post(b.x, b.z, b.y, b.y + 1.9f, 0.03f, 0.03f, {0.5f, 0.5f, 0.5f});
                    metal.cyl(a + Vec3{0.f, 1.85f, 0.f}, b + Vec3{0.f, 1.85f, 0.f}, 0.006f, 0.006f, 4, {0.8f, 0.8f, 0.8f}, false);
                    const Vec3 m = (a + b) * 0.5f;
                    props.box(m + Vec3{0.f, 1.35f, 1.f}, {0.01f, 0.5f, 0.7f}, {0.85f, 0.84f, 0.8f});
                }
                fruitTrees.push_back(P(L, row == 0 ? u0 + 11.f : u1 - 11.f, v1 + 4.f + 3.f * hash01(ps + 13u)));
                if (hash01(ps + 17u) < 0.5f) fruitTrees.push_back(P(L, row == 0 ? u0 + 2.5f : u1 - 2.5f, v1 + 2.5f));
            }
        std::fprintf(stderr, "milmesgrund: %d allotment parcels\n", parcel);
    }

    // --- the brook (Milmesbach): a glossy dark ribbon in its channel ----------------------------
    {
        for (float v = 60.f; v > -300.f; v -= 1.f) {
            auto bp = [&](float vv, float off) {
                const float u = kBrookU + 2.f * std::sin(vv * 0.05f) + off;
                const float x = u + streetX(vv);
                return Vec3{x, L.height(x - off, vv) + 0.55f, vv};
            };
            const Vec3 a = bp(v, -1.5f), b = bp(v, 1.5f), c = bp(v - 1.f, 1.5f), e = bp(v - 1.f, -1.5f);
            water.quad(a, e, c, b, {0.05f, 0.07f, 0.06f});
        }
    }

    // --- cars ---------------------------------------------------------------------------------
    struct Blinker { Vec3 pos; Vec3 color; int kind; }; // kind 0 hazard, 1 police blue, 2 headlights
    std::vector<Blinker> blinkers;
    Vec3 burningCar, crashCar;
    {
        CarMeshes cm{&metal, &glass, &darkM, &chrome, &headL, &tailL};
        CarMeshes burnt{&charred, &darkM, &darkM, &darkM, &darkM, &darkM};
        const Vec3 colors[] = {{0.55f, 0.05f, 0.04f}, {0.12f, 0.2f, 0.42f}, {0.7f, 0.7f, 0.72f}, {0.08f, 0.08f, 0.09f},
                               {0.85f, 0.85f, 0.83f}, {0.25f, 0.35f, 0.22f}, {0.45f, 0.4f, 0.32f}, {0.55f, 0.75f, 0.85f}};
        // parked along the right curb (half on the sidewalk is forbidden, they did it anyway)
        const float parkedV[] = {-3.f, -10.f, -33.f, -58.f, -72.f, -80.f, -125.f, -133.f, -150.f, -205.f};
        int k = 0;
        for (float v : parkedV) {
            const CarKind kinds[] = {CarKind::Hatch, CarKind::Kombi, CarKind::Sedan, CarKind::Small, CarKind::Van};
            const CarKind kind = k == 3 ? CarKind::Small : kinds[(k * 3) % 5];
            const Vec3 col = k == 3 ? Vec3{0.55f, 0.72f, 0.80f} : colors[k % 8];
            const float yaw = streetYaw(v) + 3.1415926f + 0.04f * (uni(rng) - 0.5f);
            buildCar(cm, placeXf(S(2.05f, v), yaw), kind, col, false, k == 5 ? 1.1f : 0.f);
            ++k;
        }
        // left side: two in driveways direction, one on the road
        buildCar(cm, placeXf(S(-2.05f, -112.f), streetYaw(-112.f)), CarKind::Kombi, colors[6]);
        buildCar(cm, placeXf(S(-2.05f, -160.f), streetYaw(-160.f) + 0.05f), CarKind::Hatch, colors[1], false, 0.9f);
        // crashed into the lamp at v = -43: front crumpled, driver door open, hazard lights on
        crashCar = S(3.2f, -41.5f);
        buildCar(cm, placeXf(crashCar, streetYaw(-41.f) + 0.75f), CarKind::Sedan, colors[2], false, 1.25f, 0.45f);
        for (float sx : {-1.f, 1.f}) {
            const Vec3 local = Vec3{sx * 0.72f, 0.82f, 1.85f};
            const Mat4 xf = placeXf(crashCar, streetYaw(-41.f) + 0.75f);
            const Vec4 w = xf * Vec4{local, 1.f};
            hazard.box({w.x, w.y, w.z}, {0.09f, 0.05f, 0.09f}, {1.f, 1.f, 1.f});
            const Vec4 r = xf * Vec4{Vec3{sx * 0.72f, 0.85f, -2.3f}, 1.f};
            hazard.box({r.x, r.y, r.z}, {0.09f, 0.05f, 0.06f}, {1.f, 1.f, 1.f});
            blinkers.push_back({{w.x, w.y, w.z}, {1.f, 0.45f, 0.05f}, 0});
        }
        // police car across the left lane, both doors open, blue lights
        {
            const float v = -63.f;
            const float yaw = streetYaw(v) + 1.2f;
            const Vec3 p = S(-0.6f, v);
            buildCar(cm, placeXf(p, yaw), CarKind::Kombi, {0.88f, 0.88f, 0.9f}, false, 1.3f);
            metal.xf = placeXf(p, yaw);
            for (float sx : {-1.f, 1.f}) metal.box({sx * 0.9f, 0.62f, 0.f}, {0.012f, 0.1f, 2.1f}, {0.05f, 0.18f, 0.55f}); // livery
            metal.box({0.f, 1.63f, -0.35f}, {0.55f, 0.05f, 0.14f}, {0.2f, 0.2f, 0.22f});
            metal.xf = Mat4{};
            policeBlue.xf = placeXf(p, yaw);
            policeBlue.box({-0.3f, 1.72f, -0.35f}, {0.2f, 0.06f, 0.12f}, {1.f, 1.f, 1.f});
            policeBlue.box({0.3f, 1.72f, -0.35f}, {0.2f, 0.06f, 0.12f}, {1.f, 1.f, 1.f});
            policeBlue.xf = Mat4{};
            blinkers.push_back({p + toWorld({0.f, 0.f, 0.f}) * 0.f + Vec3{0.f, 1.9f, 0.f}, {0.15f, 0.3f, 1.f}, 1});
            // headlights still on, pointing down the street
            headL.xf = Mat4{};
            const Vec3 fwd{std::sin(yaw), 0.f, std::cos(yaw)};
            blinkers.push_back({p + fwd * 2.4f + Vec3{0.f, 0.75f, 0.f}, fwd, 2});
        }
        // burnt-out car in the middle of the road (burns on through the day)
        burningCar = S(0.4f, -101.f);
        buildCar(burnt, placeXf(burningCar, streetYaw(-101.f) - 0.35f), CarKind::Hatch, {}, true);
        // barricade across the road at the bend: pallets, planks, oil drums, a construction barrier
        for (int i = 0; i < 6; ++i) {
            const float u = -4.f + i * 1.5f + 0.3f * (uni(rng) - 0.5f);
            const Vec3 p = S(u, -186.f + 0.6f * (uni(rng) - 0.5f));
            wood.xf = placeXf(p, streetYaw(-186.f) + 0.3f * (uni(rng) - 0.5f), 0.f, 0.f);
            for (int s = 0; s < 3; ++s) wood.box({0.f, 0.05f + s * 0.15f, 0.f}, {0.6f, 0.05f, 0.4f}, {0.5f, 0.4f, 0.28f});
            wood.box({0.f, 1.0f, -0.2f}, {0.7f, 0.08f, 0.02f}, {0.45f, 0.36f, 0.24f});
            wood.xf = Mat4{};
            if (i % 2 == 0) {
                const Vec3 d = S(u + 0.7f, -184.5f);
                props.cyl(d, d + Vec3{0.f, 0.88f, 0.f}, 0.29f, 0.29f, 14, i == 2 ? Vec3{0.15f, 0.3f, 0.5f} : Vec3{0.45f, 0.18f, 0.08f});
            }
        }
        {
            const Vec3 b = S(-1.5f, -189.f);
            props.xf = placeXf(b, streetYaw(-189.f));
            props.post(-1.f, 0.f, 0.f, 1.0f, 0.04f, 0.04f, {0.9f, 0.9f, 0.9f});
            props.post(1.f, 0.f, 0.f, 1.0f, 0.04f, 0.04f, {0.9f, 0.9f, 0.9f});
            for (int s = 0; s < 8; ++s)
                props.box({-0.875f + s * 0.25f, 0.85f, 0.f}, {0.125f, 0.12f, 0.02f}, s % 2 ? Vec3{0.9f, 0.9f, 0.9f} : Vec3{0.75f, 0.05f, 0.04f});
            props.xf = Mat4{};
        }
    }

    // --- debris and blood -------------------------------------------------------------------------
    {
        // glass shards and debris around the crash, a trail of blood from the car door
        for (int i = 0; i < 60; ++i) {
            const float u = 1.f + 4.f * uni(rng), v = -38.f - 7.f * uni(rng);
            const Vec3 p = S(u, v, u > 3.1f ? 0.145f : 0.006f);
            glass.box(p, {0.03f + 0.04f * uni(rng), 0.004f, 0.03f + 0.04f * uni(rng)}, {0.8f, 0.85f, 0.85f});
        }
        auto pool = [&](float u, float v, float r, int segs) {
            const Vec3 c = S(u, v, u > 3.1f || u < -3.1f ? 0.146f : 0.01f);
            const unsigned o = blood.base();
            blood.vtx(c, {0.f, 1.f, 0.f}, {0.22f, 0.01f, 0.01f});
            for (int i = 0; i <= segs; ++i) {
                const float a = 6.2831853f * i / segs;
                const float rr = r * (0.6f + 0.5f * hash01(static_cast<unsigned>(u * 1000.f + v * 77.f) + i * 13u));
                blood.vtx(c + Vec3{std::cos(a) * rr, 0.f, std::sin(a) * rr}, {0.f, 1.f, 0.f}, {0.14f, 0.008f, 0.008f});
            }
            for (int i = 0; i < segs; ++i)
                blood.d.indices.insert(blood.d.indices.end(), {o, o + 2 + static_cast<unsigned>(i), o + 1 + static_cast<unsigned>(i)});
        };
        for (int i = 0; i < 14; ++i) pool(1.2f - i * 0.35f + 0.2f * uni(rng), -40.f - i * 0.9f, 0.18f + 0.1f * uni(rng), 10);
        pool(-1.2f, -44.5f, 1.1f, 18);
        pool(-0.5f, -66.f, 0.9f, 18);
        pool(2.f, -12.f, 0.6f, 14);
        pool(-4.2f, -24.f, 0.5f, 12);
        for (int i = 0; i < 25; ++i) pool(-3.f + 6.f * uni(rng), -5.f - 200.f * uni(rng), 0.1f + 0.25f * uni(rng), 8);
        // scattered stuff: cardboard boxes, a suitcase, newspapers
        for (int i = 0; i < 18; ++i) {
            const float u = -4.5f + 9.f * uni(rng), v = -10.f - 170.f * uni(rng);
            const Vec3 p = S(u, v, std::fabs(u) > 3.1f ? 0.14f : 0.f);
            props.xf = placeXf(p, uni(rng) * 6.28f);
            if (i % 3 == 0) props.box({0.f, 0.2f, 0.f}, {0.3f, 0.2f, 0.25f}, {0.55f, 0.42f, 0.26f});
            else if (i % 3 == 1) props.box({0.f, 0.005f, 0.f}, {0.22f, 0.004f, 0.3f}, {0.8f, 0.8f, 0.76f});
            else props.box({0.f, 0.12f, 0.f}, {0.35f, 0.12f, 0.1f}, {0.1f, 0.12f, 0.2f});
            props.xf = Mat4{};
        }
    }

    // --- upload the batched meshes ------------------------------------------------------------------
    auto entry = [&](const std::string& name, MB& mb, float rough, std::uint32_t mat, bool shadow = true) {
        return addNode(name, mb.d, rough, mat, shadow);
    };
    entry("paint", paint, 0.5f, 3, false);
    entry("props", props, 0.75f, 33);
    if (scene::MeshEntry* e = entry("metal", metal, 0.35f, 34)) e->metallic = 0.3f;
    if (scene::MeshEntry* e = entry("glass", glass, 0.04f, 9, false)) {
        e->metallic = 0.7f;
        e->albedo = {0.35f, 0.38f, 0.42f};
    }
    entry("dark", darkM, 0.6f, 33);
    if (scene::MeshEntry* e = entry("chrome", chrome, 0.2f, 34)) e->metallic = 0.9f;
    if (scene::MeshEntry* e = entry("foliage", foliage, 0.9f, 31)) e->subsurface = 0.3f;
    if (scene::MeshEntry* e = entry("blood", blood, 0.2f, 36, false)) e->metallic = 0.f;
    if (scene::MeshEntry* e = entry("brook", water, 0.03f, 37, false)) e->metallic = 0.2f;
    entry("wood", wood, 0.8f, 7);
    entry("charred", charred, 0.95f, 33);
    entry("binsGrey", binsGrey, 0.6f, 33, true);
    if (auto* e = entry("binsBlue", binsBlue, 0.6f, 33)) e->albedo = {0.25f, 0.4f, 1.6f};
    if (auto* e = entry("binsYellow", binsYellow, 0.6f, 33)) e->albedo = {1.8f, 1.5f, 0.2f};
    if (auto* e = entry("binsBrown", binsBrown, 0.6f, 33)) e->albedo = {0.9f, 0.55f, 0.3f};
    scene::MeshEntry* lampE = entry("lampGlass", lampGlow, 0.2f, 35, false);
    scene::MeshEntry* laubeE = entry("shedWindows", laubeGlow, 0.1f, 9, false);
    scene::MeshEntry* headE = entry("headlights", headL, 0.1f, 35, false);
    scene::MeshEntry* tailE = entry("taillights", tailL, 0.2f, 35, false);
    scene::MeshEntry* hazardE = entry("hazard", hazard, 0.2f, 35, false);
    scene::MeshEntry* blueE = entry("policeLights", policeBlue, 0.2f, 35, false);
    if (headE) headE->albedo = {0.9f, 0.9f, 0.85f};
    if (hazardE) hazardE->albedo = {0.9f, 0.45f, 0.05f};
    if (blueE) blueE->albedo = {0.1f, 0.2f, 0.9f};
    if (laubeE) laubeE->albedo = {0.5f, 0.45f, 0.35f};
    if (lampE) lampE->albedo = {0.9f, 0.9f, 0.85f};
    if (auto* e = entry("signStreet", signStreet, 0.4f, 34, false)) e->albedoTexture = textures[0].get();
    if (auto* e = entry("signKgv", signKgv, 0.6f, 7, false)) e->albedoTexture = textures[1].get();
    if (auto* e = entry("signBus", signBus, 0.4f, 34, false)) e->albedoTexture = textures[2].get();
    std::fprintf(stderr, "milmesgrund: props %.0f ms\n", ms());

    // --- vegetation (G37): autumn species --------------------------------------------------------
    std::vector<std::unique_ptr<Plant>> plants;
    {
        struct Kind { float temp, hum, dens; unsigned seed; pg::PlantHabit habit; float scale; float season; };
        const Kind kinds[] = {
            {0.50f, 0.55f, 0.2f, 11u, pg::PlantHabit::Tree, 1.1f, 0.55f},  // linden (street, slopes)
            {0.45f, 0.60f, 0.6f, 22u, pg::PlantHabit::Tree, 1.2f, 0.75f},  // beech/oak
            {0.20f, 0.55f, 0.6f, 44u, pg::PlantHabit::Tree, 1.25f, 0.f},   // spruce
            {0.40f, 0.65f, 0.3f, 51u, pg::PlantHabit::Tree, 1.0f, 0.9f},   // birch-like, yellow
            {0.55f, 0.50f, 0.f, 61u, pg::PlantHabit::Tree, 0.55f, 0.6f},   // small fruit tree
            {0.55f, 0.55f, 0.f, 201u, pg::PlantHabit::Shrub, 1.f, 0.5f},
            {0.50f, 0.80f, 0.f, 207u, pg::PlantHabit::Shrub, 1.f, 0.1f},   // hedge (privet / hornbeam)
        };
        pg::VegetationGenerator gen;
        for (const Kind& k : kinds) {
            pg::EcoEnvironment eco;
            eco.temperature = k.temp;
            eco.humidity = k.hum;
            eco.standDensity = k.dens;
            eco.windDir = fm::normalize(Vec3{1.f, 0.f, 0.3f});
            eco.windExposure = 0.15f;
            eco.season = k.season;
            eco.seed = k.seed;
            pg::VegetationParams p = pg::VegetationGenerator::randomParams(eco, k.seed, k.habit);
            p.scale *= k.scale;
            if (args.res < 0.5f) p.sca.attractors = std::max(60, p.sca.attractors / 6);
            const pg::VegetationMesh vm = gen.generate(p);
            auto pl = std::make_unique<Plant>();
            pl->branches.setMeshData(vm.branches);
            pl->leaves.setMeshData(vm.leaves);
            pl->height = vm.height;
            plants.push_back(std::move(pl));
        }
    }
    int treeCount = 0;
    auto addTree = [&](const Vec3& p, int kind, float s) {
        scene::Node& n = world.createChild("tree" + std::to_string(treeCount++));
        n.translation = p - Vec3{0.f, 0.12f, 0.f};
        n.scale = {s, s, s};
        n.rotation = fm::fromAxisAngle(uni(rng) * 6.283f, {0.f, 1.f, 0.f});
        auto& mc = n.attach<scene::MeshComponent>();
        scene::MeshEntry& be = mc.addMesh(&plants[kind]->branches);
        be.roughness = 0.9f;
        be.materialId = 30;
        scene::MeshEntry& le = mc.addMesh(&plants[kind]->leaves);
        le.roughness = 0.7f;
        le.subsurface = 0.25f;
        le.materialId = 30;
    };
    {
        // street trees on the right verge
        for (float v : {24.f, -4.f, -56.f, -78.f, -122.f, -146.f}) addTree(P(L, 7.0f, v), 0, 0.85f + 0.2f * uni(rng));
        for (const Vec3& p : fruitTrees) addTree(p, 4, 0.8f + 0.3f * uni(rng));
        // wood beyond the brook and above the houses, a few in front gardens
        for (int i = 0, placed = 0; i < 6000 && placed < 230; ++i) {
            const bool right = uni(rng) < 0.68f;
            const float u = right ? kBrookU + 3.f + 80.f * uni(rng) : -38.f - 80.f * uni(rng);
            const float v = 50.f - 330.f * uni(rng);
            if (!right && u > -36.f && uni(rng) < 0.5f) continue;
            const float x = u + streetX(v);
            const int kind = right ? (uni(rng) < 0.4f ? 2 : (uni(rng) < 0.5f ? 1 : 3)) : (uni(rng) < 0.5f ? 0 : 1);
            addTree({x, L.height(x, v), v}, kind, 0.8f + 0.5f * uni(rng));
            ++placed;
        }
        for (int i = 0; i < 26; ++i) { // brook-side shrubs
            const float v = 40.f - 300.f * uni(rng);
            const float u = kBrookU + 2.f * std::sin(v * 0.05f) + (uni(rng) < 0.5f ? -3.2f : 3.2f);
            addTree(P(L, u, v), 5, 0.8f + 0.5f * uni(rng));
        }
        for (const HouseSite& s : sites) // one tree behind each house
            addTree(P(L, s.u + (s.left ? -9.f : 9.f), s.v + 3.f * (uni(rng) - 0.5f)), s.left ? 1 : 0, 0.7f + 0.3f * uni(rng));
    }
    {
        // hedges: one instanced (culled) draw per part over all hedge segments; the shrub is
        // normalized to ~1 m height so the instance scale is the hedge height
        scene::Node& hn = world.createChild("hedges");
        hn.instancing.enabled = true;
        hn.instancing.culled = true;
        hn.instancing.layout = scene::InstanceLayout::Explicit;
        const float norm = 1.f / std::max(0.3f, plants[6]->height);
        for (const Mat4& m : hedgeXf) hn.instancing.transforms.push_back(m * fm::scale({norm * 1.3f, norm, norm * 1.3f}));
        auto& mc = hn.attach<scene::MeshComponent>();
        scene::MeshEntry& be = mc.addMesh(&plants[6]->branches);
        be.roughness = 0.9f;
        be.materialId = 31;
        scene::MeshEntry& le = mc.addMesh(&plants[6]->leaves);
        le.roughness = 0.75f;
        le.subsurface = 0.12f;
        le.albedo = {0.45f, 0.52f, 0.4f}; // clipped, dense, darker than free-growing shrubs
        le.materialId = 31;
        std::fprintf(stderr, "milmesgrund: %zu hedge shrubs\n", hedgeXf.size());
    }
    std::fprintf(stderr, "milmesgrund: %d trees %.0f ms\n", treeCount, ms());

    // --- grass: lawns, verges, gardens (instanced, dense near the camera) ----------------------------
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> grassMeshes;
    {
        const pg::GrassKind kinds[2] = {pg::GrassKind::Meadow, pg::GrassKind::Dry};
        scene::Node* layer[2];
        for (int k = 0; k < 2; ++k) {
            grassMeshes.push_back(std::make_unique<fuhgl::render::Mesh>());
            grassMeshes.back()->setMeshData(pg::makeGrassTuft(kinds[k], 7u + k, args.res < 0.5f ? 5 : 9));
            layer[k] = &world.createChild(k == 0 ? "grassMeadow" : "grassDry");
            layer[k]->instancing.enabled = true;
            layer[k]->instancing.culled = true;
            layer[k]->instancing.layout = scene::InstanceLayout::Explicit;
            scene::MeshEntry& ge = layer[k]->attach<scene::MeshComponent>().addMesh(grassMeshes.back().get());
            ge.roughness = 0.8f;
            ge.castShadow = false;
            ge.subsurface = 0.15f;
            ge.materialId = 12;
        }
        const int cap = static_cast<int>(45000 * std::min(1.f, args.res));
        int total = 0;
        for (int i = 0; i < cap * 6 && total < cap; ++i) {
            const float u = -40.f + 100.f * uni(rng), v = 40.f - 250.f * uni(rng);
            const float dcam = std::hypot(u, v - 14.f);
            if (uni(rng) > 22.f / (dcam + 6.f)) continue;
            if (std::fabs(u) < 6.f) continue;
            if (inGarden(u, v) && std::fabs(u - kPathU) < 1.6f) continue;
            bool onHouse = false;
            for (const Pad& p : L.pads) onHouse |= u > p.u0 + 0.8f && u < p.u1 - 0.8f && v < p.v0 - 0.8f && v > p.v1 + 0.8f;
            if (onHouse) continue;
            const float x = u + streetX(v), h = L.height(x, v);
            const int k = uni(rng) < 0.35f ? 1 : 0;
            const float s = (0.7f + 0.6f * uni(rng)) * (1.f + 0.5f * sstep(20.f, 80.f, dcam));
            layer[k]->instancing.transforms.push_back(fm::translate({x, h - 0.03f, v}) * fm::rotateY(uni(rng) * 6.283f) *
                                                      fm::scale({s, s * (0.7f + 0.5f * uni(rng)), s}));
            ++total;
        }
        std::fprintf(stderr, "milmesgrund: %d grass tufts\n", total);
    }

    // --- the dead -------------------------------------------------------------------------------------
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> zombieMeshes;
    int zombieCount = 0;
    if (args.zombies > 0) {
        const int variants = std::min(args.zombies, 14);
        for (int v = 0; v < variants; ++v) {
            const int res = static_cast<int>((v < 5 ? 200.f : 120.f) * args.res);
            auto m = std::make_unique<fuhgl::render::Mesh>();
            m->setMeshData(zombieMesh(1200u + 41u * v, v % 3 == 1 ? pg::Sex::Female : pg::Sex::Male, 19.f + 5.f * v,
                                      std::max(res, 40), 0.13f * v, v % 3 == 0 || v == 4));
            zombieMeshes.push_back(std::move(m));
        }
        std::fprintf(stderr, "milmesgrund: %d zombie variants %.0f ms\n", variants, ms());
        struct Z { float u, v; int variant; float yaw; bool face; };
        std::vector<Z> zs = {
            // the closest ones, right in front of the camera
            {-0.9f, 8.5f, 0, 0.f, true}, {2.2f, 5.f, 1, 0.f, true}, {-2.6f, 2.f, 2, 0.f, true}, {0.6f, -1.f, 4, 0.f, true},
            // at the crashed car and the police car
            {1.6f, -45.f, 5, 0.6f, false}, {0.2f, -41.5f, 6, -1.f, false}, {-1.6f, -61.f, 7, 2.6f, false},
            {-2.2f, -66.f, 8, 1.2f, false}, {0.8f, -64.5f, 9, -2.f, false},
            // waiting for the bus that will never come
            {4.6f, -23.f, 10, 0.f, true}, {4.3f, -26.f, 11, -0.5f, false},
            // in the gardens, behind the fences
            {14.f, -40.f, 12, 1.2f, false}, {20.f, -70.f, 13, 0.4f, false}, {31.f, -55.f, 5, -2.f, false},
            {37.f, -96.f, 6, 3.f, false}, {kPathU, -30.f, 7, 0.f, true}, {kPathU + 0.6f, -80.f, 8, 0.2f, true},
            // around the burning car
            {-1.5f, -97.f, 9, 0.f, true}, {2.6f, -104.f, 10, 2.8f, false}, {-0.3f, -106.f, 11, 0.f, true},
            // front gardens
            {-9.f, -26.f, 12, 1.4f, false}, {-8.f, -93.f, 13, 0.f, true}, {9.5f, 14.f, 3, -1.f, true},
        };
        while (static_cast<int>(zs.size()) < args.zombies) { // the horde coming up the street
            const float t = std::pow(uni(rng), 0.7f);
            const float v = -14.f - 190.f * t;
            const float u = -4.8f + 9.6f * uni(rng);
            bool clash = false;
            for (const Z& o : zs) clash |= std::hypot(o.u - u, o.v - v) < 1.2f;
            if (std::hypot(u - 0.4f, v + 101.f) < 3.f || std::hypot(u - 3.2f, v + 41.5f) < 3.f) clash = true; // cars
            if (clash) continue;
            zs.push_back({u, v, 4 + static_cast<int>(uni(rng) * 10.f) % 10, 0.f, true});
        }
        for (std::size_t i = 0; i < zs.size(); ++i) {
            const Z& z = zs[i];
            const float x = z.u + streetX(z.v);
            float yaw = z.face ? std::atan2(1.0f - x, 14.f - z.v) + (uni(rng) - 0.5f) * 0.5f : z.yaw;
            const float y = std::fabs(z.u) < 3.1f ? streetY(z.v) : std::fabs(z.u) < 5.4f ? streetY(z.v) + 0.14f : L.height(x, z.v);
            const float s = 0.93f + 0.12f * uni(rng);
            scene::Node& n = world.createChild("zombie" + std::to_string(i));
            n.translation = {x, y - 0.03f, z.v};
            n.scale = {s, s, s};
            n.rotation = fm::fromAxisAngle(yaw, {0.f, 1.f, 0.f});
            scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(zombieMeshes[z.variant % zombieMeshes.size()].get());
            e.roughness = 0.55f;
            e.subsurface = 0.15f;
            e.materialId = 20;
        }
        zombieCount = static_cast<int>(zs.size());
        std::fprintf(stderr, "milmesgrund: %d zombies\n", zombieCount);
    }

    // --- lights: street lamps, sheds, blinkers, fires ------------------------------------------------
    std::vector<scene::LightComponent*> lampLights, shedLights;
    for (std::size_t i = 0; i < lamps.size(); ++i) {
        if (lamps[i].broken) continue;
        scene::Node& n = world.createChild("lampLight" + std::to_string(i));
        n.translation = lamps[i].pos;
        auto& lc = n.attach<scene::LightComponent>();
        lc.light = fuhgl::render::Light::point({0.f, 0.f, 0.f}, {1.0f, 0.72f, 0.42f}, 0.f, 22.f);
        lampLights.push_back(&lc);
    }
    for (std::size_t i = 0; i < sheds.size() && i < 6; ++i) {
        scene::Node& n = world.createChild("shedLight" + std::to_string(i));
        n.translation = sheds[i].window + Vec3{0.f, 0.2f, 0.f};
        auto& lc = n.attach<scene::LightComponent>();
        lc.light = fuhgl::render::Light::point({0.f, 0.f, 0.f}, {1.0f, 0.6f, 0.3f}, 0.f, 8.f);
        shedLights.push_back(&lc);
    }
    std::vector<scene::LightComponent*> blinkLights;
    for (const Blinker& b : blinkers) {
        scene::Node& n = world.createChild("blink");
        n.translation = b.pos;
        auto& lc = n.attach<scene::LightComponent>();
        if (b.kind == 2) lc.light = fuhgl::render::Light::spot({0.f, 0.f, 0.f}, fm::normalize(b.color + Vec3{0.f, -0.12f, 0.f}),
                                                                {1.f, 0.95f, 0.85f}, 0.f, 0.25f, 0.5f);
        else lc.light = fuhgl::render::Light::point({0.f, 0.f, 0.f}, b.color, 0.f, b.kind == 1 ? 16.f : 7.f);
        blinkLights.push_back(&lc);
    }
    std::vector<particles::ParticleSystem*> systems;
    std::vector<scene::FireComponent*> fires;
    {
        int fi = 0;
        auto addFire = [&](const Vec3& p, float radius, float height, float light, float range, bool smoke) {
            scene::Node& n = world.createChild("fire" + std::to_string(fi));
            n.translation = p;
            auto& fc = n.attach<scene::FireComponent>();
            fc.fire.radius = radius;
            fc.fire.height = height;
            fc.fire.temperature = 1450.f;
            fc.fire.turbulence = 1.2f;
            fc.fire.soot = 0.6f;
            fc.fire.plumeHeight = height * 2.2f;
            fc.fire.eddyScale = 0.07f * radius / 0.3f;
            fc.fire.seed = 7u + 13u * fi;
            fc.lightIntensity = light;
            fc.lightRange = range;
            fires.push_back(&fc);
            const Vec3 wp = toWorld(p);
            if (smoke) {
                auto& em = world.createChild("smoke" + std::to_string(fi)).attach<scene::ParticleEmitterComponent>();
                em.config.position = wp + Vec3{0.f, height * 0.9f, 0.f};
                em.config.spawnBox = {radius * 0.6f, 0.2f, radius * 0.6f};
                em.config.speed = 1.6f;
                em.config.spread = 0.3f;
                em.config.rate = 9.f;
                em.config.lifetime = 11.f;
                em.config.size = radius * 1.0f;
                em.config.grow = 0.5f;
                em.config.color = {0.035f, 0.032f, 0.03f};
                em.config.alpha = 0.07f;
                em.config.gravity = 0.4f;
                em.config.wind = {0.6f, 0.f, 0.2f};
                em.config.drag = 0.35f;
                em.config.seed = 31u + fi;
                em.config.blend = particles::BlendMode::Alpha;
                if (em.system.create(2048, em.config)) systems.push_back(&em.system);
            }
            auto& em = world.createChild("embers" + std::to_string(fi)).attach<scene::ParticleEmitterComponent>();
            em.config.position = wp + Vec3{0.f, height * 0.4f, 0.f};
            em.config.spawnBox = {radius * 0.7f, 0.3f, radius * 0.7f};
            em.config.speed = 3.5f;
            em.config.spread = 0.6f;
            em.config.rate = 25.f;
            em.config.lifetime = 2.2f;
            em.config.size = 0.04f;
            em.config.grow = 0.f;
            em.config.color = {3.f, 3.f, 3.f};
            em.config.alpha = 1.f;
            em.config.gravity = 1.2f;
            em.config.wind = {0.8f, 0.f, 0.3f};
            em.config.drag = 0.8f;
            em.config.temperature = 1800.f;
            em.config.streak = 0.04f;
            em.config.seed = 77u + fi;
            em.config.blend = particles::BlendMode::Additive;
            if (em.system.create(1024, em.config)) systems.push_back(&em.system);
            ++fi;
        };
        addFire(burningCar + Vec3{0.f, 0.7f, 0.2f}, 0.9f, 2.2f, 220.f, 24.f, true);
        addFire(S(1.9f, -184.5f, 0.88f), 0.25f, 0.8f, 60.f, 12.f, false); // oil-drum fire at the barricade
        addFire(P(L, 37.f, -114.f, 0.2f), 1.3f, 3.0f, 260.f, 26.f, true);  // a garden shed is burning
    }

    // --- rain + lightning bolt ----------------------------------------------------------------------
    scene::ParticleEmitterComponent& rainComp = scene.root().createChild("rain").attach<scene::ParticleEmitterComponent>();
    if (!rainComp.system.create(36000, weather::rainVolumeConfig(wcomp.system.params(), {0.f, 0.f, 0.f}, 16.f))) {
        std::fprintf(stderr, "milmesgrund: rain particle system create failed\n");
        return 1;
    }
    fuhgl::render::Mesh boltMesh;
    scene::Node& boltNode = scene.root().createChild("bolt");
    scene::MeshEntry* boltEntry = nullptr;

    // --- camera, effects, renderer ------------------------------------------------------------------
    fuhgl::FirstPersonCamera cam;
    cam.fovY = fm::radians(55.f);
    cam.nearPlane = 0.1f;
    cam.farPlane = 1500.f;
    scene.root().createChild("camera").attach<scene::CameraComponent>().camera = &cam;
    auto aim = [&](const Vec3& localPos, const Vec3& localTarget, float extraYaw = 0.f) {
        cam.position = toWorld(localPos);
        const Vec3 d = fm::normalize(toWorld(localTarget) - cam.position);
        cam.yaw = std::atan2(d.x, -d.z) + extraYaw;
        cam.pitch = std::asin(d.y);
    };

    auto& fx = scene.root().effects;
    for (render::Effect e : {render::Effect::Taa, render::Effect::Upscale, render::Effect::Tonemap, render::Effect::CsmShadows,
                             render::Effect::Hbao, render::Effect::Ssr, render::Effect::Bloom, render::Effect::VolumetricFog,
                             render::Effect::Particles, render::Effect::Subsurface, render::Effect::Fire,
                             render::Effect::HeatHaze, render::Effect::Sky, render::Effect::Wetness,
                             render::Effect::Lightning, render::Effect::LensFlare, render::Effect::Vignette})
        fx.enable(e);
    scene::EffectParams prm = fx.params;
    prm.exposure = 1.f;
    prm.taaBlend = 0.1f;
    prm.shadowRadius = 90.f;
    prm.shadowZNear = 0.5f;
    prm.shadowZFar = 500.f;
    prm.ssrMaxSteps = 40;
    prm.ssrMaxDist = 45.f;
    prm.ssrStrength = 0.55f;
    prm.bloomThreshold = 1.3f;
    prm.bloomStrength = 0.45f;
    prm.bloomRadius = 1.3f;
    prm.volumetricHeightFalloff = 9.f;
    prm.volumetricNoiseScale = 12.f;
    prm.volumetricAnisotropy = 0.55f;
    prm.volumetricMaxDist = 220.f;
    prm.volumetricSteps = 32;
    prm.volumetricPointLights = 0.06f;
    prm.godRays = true;
    prm.godRaySamples = 48;
    prm.wetnessNoiseScale = 4.f;
    prm.sssScale = 0.8f;

    render::DeferredRenderer renderer;
    if (!renderer.create(args.width, args.height, 0)) {
        std::fprintf(stderr, "milmesgrund: renderer create failed\n");
        return 1;
    }
    renderer.setRenderScale(args.scale);
    renderer.enableCsmShadows(2048, 3);
    {
        using render::WetSurface;
        renderer.setWetSurface(1, WetSurface::porous());   // terrain
        renderer.setWetSurface(3, {1.f, 0.30f, 0.9f});     // asphalt: film + puddles
        renderer.setWetSurface(5, WetSurface::sealed());   // walls
        renderer.setWetSurface(6, {1.f, 0.25f, 0.f});      // roofs
        renderer.setWetSurface(7, WetSurface::wood());
        renderer.setWetSurface(8, WetSurface::wood());
        renderer.setWetSurface(9, WetSurface::dry());      // glass
        renderer.setWetSurface(12, WetSurface::vegetation());
        renderer.setWetSurface(30, WetSurface::vegetation());
        renderer.setWetSurface(31, WetSurface::vegetation());
        renderer.setWetSurface(33, WetSurface::sealed());
        renderer.setWetSurface(34, {1.f, 0.15f, 0.f});     // car paint, metal: beading water
        renderer.setWetSurface(20, {0.6f, 0.3f, 0.f});     // the dead get wet too
    }

    // pre-simulate smoke so the plumes stand at full height
    for (int i = 0; i < 500; ++i)
        for (particles::ParticleSystem* ps : systems) ps->update(1.f / 30.f);
    std::fprintf(stderr, "milmesgrund: scene ready %.0f ms\n", ms());

    // --- per time-of-day lighting: lamps switch on at dusk, windows, blinkers ---------------------------
    float animT = 0.f;
    bool noVolume = false;
    auto setLights = [&](float night, float t) {
        const float on = sstep(0.25f, 0.6f, night); // the lamp photocells switch on in the dusk
        for (std::size_t i = 0; i < lampLights.size(); ++i) {
            float k = on;
            if (i == 7) k *= 0.25f + 0.75f * (std::sin(t * 31.f) > 0.3f ? 1.f : 0.f); // a dying lamp flickers
            lampLights[i]->light.intensity = 38.f * k;
        }
        if (lampE) lampE->emissive = Vec3{5.5f, 4.2f, 2.6f} * on;
        for (std::size_t i = 0; i < litWindows.size(); ++i)
            litWindows[i]->emissive = Vec3{2.4f, 1.45f, 0.6f} * (night * (0.7f + 0.5f * hash01(static_cast<unsigned>(i) * 77u)));
        if (laubeE) laubeE->emissive = Vec3{2.6f, 1.3f, 0.4f} * night;
        for (scene::LightComponent* l : shedLights) l->light.intensity = 3.5f * night;
        // blinkers work day and night (the batteries are still alive)
        const bool hazardOn = std::fmod(t, 0.8f) < 0.42f;
        const bool blueA = std::fmod(t * 1.7f, 1.f) < 0.5f;
        if (hazardE) hazardE->emissive = Vec3{8.f, 3.2f, 0.4f} * (hazardOn ? 1.f : 0.f);
        if (blueE) blueE->emissive = Vec3{0.6f, 1.4f, 9.f} * (blueA ? 1.f : 0.25f);
        if (headE) headE->emissive = Vec3{4.f, 3.9f, 3.5f} * (0.3f + 0.7f * night);
        if (tailE) tailE->emissive = Vec3{1.6f, 0.08f, 0.05f} * night;
        for (std::size_t i = 0; i < blinkers.size(); ++i) {
            const int kind = blinkers[i].kind;
            float k = 0.f;
            if (kind == 0) k = hazardOn ? 3.f : 0.f;
            else if (kind == 1) k = blueA ? 18.f : 4.f;
            else k = 40.f;
            blinkLights[i]->light.intensity = k * (0.25f + 0.75f * night);
        }
    };

    // --- render ---------------------------------------------------------------------------------------
    auto renderFrames = [&](int frames, float dt, bool rainOn) {
        for (int i = 0; i < frames; ++i) {
            animT += dt;
            wcomp.system.update(dt);
            for (scene::FireComponent* f : fires) f->update(dt);
            for (particles::ParticleSystem* ps : systems) ps->update(dt);
            // always advance the rain volume: without rain the emitter rate drops to 0 and the
            // last drops fall out instead of freezing in the air
            (void)rainOn;
            rainComp.system.setEmitter(weather::rainVolumeConfig(wcomp.system.params(), cam.position - Vec3{0.f, 6.f, 0.f}, 16.f));
            rainComp.system.update(dt > 0.f ? dt : 1.f / 60.f);
            setLights(wcomp.system.nightFactor(), animT);
            scene::FrameData frame;
            scene.fillFrame(frame, &cam, args.width, args.height);
            frame.effects.params = prm;
            frame.effects.params.shadowCenter = cam.position + cam.forward() * 35.f;
            frame.effects.params.shadowFilter = fuhgl::render::ShadowFilter::Pcss;
            frame.effects.params.shadowLightSize = 0.4f;
            frame.weather->applyTo(frame.effects.params); // the weather owns fog / volumetric / wetness / exposure
            if (noVolume) {
                frame.effects.disable(render::Effect::VolumetricFog);
                frame.effects.params.godRays = false;
            }
            frame.effects.applyTo(renderer);
            renderer.skyTime += dt;
            renderer.volumetricTime = renderer.skyTime;
            renderer.setFires(&frame.fires);
            renderer.setInstanceBatches(&frame.instanceBatches);
            renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems, frame.lightProbes,
                            &frame.decals, frame.water, &frame.skins, &frame.subsurface, frame.weather);
            renderer.setFires(nullptr);
        }
    };
    auto save = [&](const std::string& path) {
        fuhgl::gl::flush();
        renderer.output().bind();
        std::vector<unsigned char> pixels(static_cast<std::size_t>(args.width) * args.height * 4, 0);
        fuhgl::gl::readPixels(0, 0, args.width, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, pixels.data());
        return screenshot::writePng(path.c_str(), pixels.data(), args.width, args.height);
    };
    auto setWeather = [&](weather::WeatherType type, float wetness, float tweakFog = -1.f) {
        weather::WeatherParams wp = weather::presetFor(type);
        wp.wetness = wetness;
        if (tweakFog >= 0.f) wp.fogDensity = tweakFog;
        wcomp.system.setParams(wp);
    };

    // camera presets (local coordinates)
    const float ys = streetY(14.f);
    auto camStreet = [&] { aim({1.1f, ys + 1.75f, 15.f}, {-0.3f, streetY(-70.f) + 2.2f, -70.f}); };

    if (args.timelapse > 0) {
        // one day in N frames: 05:00 -> 05:00, weather schedule by the hour
        camStreet();
        const int n = args.timelapse;
        weather::WeatherType cur = weather::WeatherType::Count;
        for (int f = 0; f < n; ++f) {
            const float hours = 5.f + 24.f * static_cast<float>(f) / static_cast<float>(n);
            const float tod = std::fmod(hours, 24.f);
            weather::WeatherType want = weather::WeatherType::Clear;
            if (hours < 9.f) want = weather::WeatherType::PartlyCloudy;
            else if (hours < 12.f) want = weather::WeatherType::Clear;
            else if (hours < 13.5f) want = weather::WeatherType::Overcast;
            else if (hours < 16.f) want = weather::WeatherType::Rain;
            else if (hours < 21.5f) want = weather::WeatherType::PartlyCloudy;
            else if (hours < 25.5f) want = weather::WeatherType::Clear;
            else want = weather::WeatherType::Thunderstorm;
            if (f == 0) setWeather(want, 0.f, 0.02f);
            else if (want != cur) wcomp.system.setTarget(want, 6.f);
            cur = want;
            wcomp.system.setTimeOfDay(tod);
            const bool rainy = wcomp.system.params().rainIntensity > 0.02f;
            if (f == 0) {
                for (int i = 0; i < 60; ++i) {
                    rainComp.system.setEmitter(weather::rainVolumeConfig(wcomp.system.params(), cam.position, 16.f));
                    rainComp.system.update(1.f / 30.f);
                }
                renderFrames(args.frames, 1.f / 30.f, rainy);
            } else {
                // simulated seconds per frame: weather transitions take a few frames; wetness lags
                for (int s = 0; s < 6; ++s) wcomp.system.update(0.25f);
                wcomp.system.setTimeOfDay(tod);
                for (int s = 0; s < 45; ++s) { // the rain volume follows the same 1.5 s
                    rainComp.system.setEmitter(weather::rainVolumeConfig(wcomp.system.params(), cam.position - Vec3{0.f, 6.f, 0.f}, 16.f));
                    rainComp.system.update(1.f / 30.f);
                }
                renderFrames(2, 1.f / 30.f, rainy);
            }
            char path[512];
            std::snprintf(path, sizeof(path), "%s_tl_%03d.png", args.prefix.c_str(), f);
            if (!save(path)) return 1;
            std::fprintf(stderr, "milmesgrund: %s (%.2f h, %s, rain %.2f wet %.2f night %.2f)\n", path, tod,
                         weather::weatherTypeName(cur), wcomp.system.params().rainIntensity, wcomp.system.params().wetness,
                         wcomp.system.nightFactor());
        }
        return 0;
    }

    struct Shot { const char* name; };
    const Shot shots[] = {{"sonnenaufgang"}, {"vormittag"}, {"regen"}, {"sonnenuntergang"}, {"nacht"}, {"gewitter"}};
    for (const Shot& sh : shots) {
        const std::string name = sh.name;
        if (!args.only.empty() && args.only != name) continue;
        renderer.resetTemporalHistory();
        bool rainOn = false;
        noVolume = false;
        if (name == "sonnenaufgang") {
            wcomp.system.setTimeOfDay(sunrise + 0.55f);
            setWeather(weather::WeatherType::PartlyCloudy, 0.25f, 0.0055f); // morning mist in the valley
            camStreet();
        } else if (name == "vormittag") {
            wcomp.system.setTimeOfDay(10.5f);
            setWeather(weather::WeatherType::Clear, 0.f);
            // from an upper window on the left side, across the street into the gardens
            aim({-5.2f, streetY(-58.f) + 7.5f, -58.f}, {26.f, streetY(-92.f) - 0.5f, -92.f});
        } else if (name == "regen") {
            wcomp.system.setTimeOfDay(15.f);
            setWeather(weather::WeatherType::Rain, 0.95f);
            rainOn = true;
            aim({-2.3f, streetY(-30.f) + 1.6f, -30.f}, {1.f, streetY(-100.f) + 0.6f, -100.f});
        } else if (name == "sonnenuntergang") {
            wcomp.system.setTimeOfDay(sunset - 0.9f);
            noVolume = true; // forward scattering against the low sun washes the frame out
            setWeather(weather::WeatherType::PartlyCloudy, 0.85f, 0.0012f); // the rain has just stopped, the air is clear
            // from down the street (on the barricade), looking back up toward the setting sun
            const Vec3 sd = wcomp.system.sunDirection();
            const Vec3 sl = R.transpose() * sd; // sun direction in local coordinates
            const Vec3 pos{1.5f, streetY(-182.f) + 14.f, -182.f};
            const Vec3 h = fm::normalize(fm::normalize(Vec3{sl.x, 0.f, sl.z}) * 0.6f + Vec3{0.f, 0.f, 1.f} * 0.4f);
            aim(pos, pos + h * 60.f + Vec3{0.f, -2.f, 0.f});
            std::fprintf(stderr, "milmesgrund: local sun at sunset (%.2f %.2f %.2f)\n", sl.x, sl.y, sl.z);
        } else if (name == "nacht") {
            wcomp.system.setTimeOfDay(22.5f);
            setWeather(weather::WeatherType::PartlyCloudy, 0.35f, 0.01f);
            camStreet();
        } else if (name == "gewitter") {
            wcomp.system.setTimeOfDay(1.0f);
            setWeather(weather::WeatherType::Thunderstorm, 1.f);
            rainOn = true;
            aim({3.8f, streetY(-12.f) + 1.7f, -12.f}, {-1.f, streetY(-75.f) + 3.f, -75.f});
        }
        if (rainOn)
            for (int i = 0; i < 75; ++i) {
                rainComp.system.setEmitter(weather::rainVolumeConfig(wcomp.system.params(), cam.position - Vec3{0.f, 6.f, 0.f}, 16.f));
                rainComp.system.update(1.f / 30.f);
            }
        else
            for (int i = 0; i < 90; ++i) { // let the drops of an earlier shot fall out
                rainComp.system.setEmitter(weather::rainVolumeConfig(weather::presetFor(weather::WeatherType::Clear), cam.position, 16.f));
                rainComp.system.update(1.f / 30.f);
            }
        const float tod = wcomp.system.timeOfDay();
        renderFrames(args.frames, 1.f / 60.f, rainOn);
        if (name == "gewitter") {
            // wait for the next strike of the seeded schedule, then show the flash frame with the bolt
            int steps = 0;
            while (wcomp.system.lightningFlash() < 0.5f && steps < 6000) {
                wcomp.system.update(0.05f);
                wcomp.system.setTimeOfDay(tod);
                ++steps;
            }
            if (wcomp.system.lightningFlash() >= 0.5f) {
                Vec3 dir = wcomp.system.lightningDirection();
                boltMesh.setMeshData(weather::makeLightningBolt(91u, dir, 70.f));
                if (!boltEntry) {
                    boltEntry = &boltNode.attach<scene::MeshComponent>().addMesh(&boltMesh);
                    boltEntry->emissive = {14.f, 16.f, 24.f};
                    boltEntry->castShadow = false;
                    boltEntry->materialId = 38;
                }
                boltNode.translation = cam.position + cam.forward() * 70.f + Vec3{-18.f, 48.f, 0.f};
                renderer.resetTemporalHistory();
                renderFrames(1, 0.f, true);
            }
        }
        const std::string path = args.prefix + "_" + name + ".png";
        if (!save(path)) {
            std::fprintf(stderr, "milmesgrund: failed to write %s\n", path.c_str());
            return 1;
        }
        const Vec3 sd = wcomp.system.sunDirection();
        std::fprintf(stderr, "milmesgrund: wrote %s (%.2f h, sun el %.1f deg, night %.2f, wet %.2f) %.0f ms\n", path.c_str(),
                     wcomp.system.timeOfDay(), std::asin(sd.y) * 57.2958f, wcomp.system.nightFactor(),
                     wcomp.system.params().wetness, ms());
    }
    std::fprintf(stderr, "milmesgrund: done (%d zombies, GL %d.%d %s)\n", zombieCount, fuhgl::gl::version().major,
                 fuhgl::gl::version().minor, fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
