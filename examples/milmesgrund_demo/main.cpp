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
// a bus stop, signs, advertising pillar, containers, benches, bollards, hydrants, roadworks
// (all from procedural/street_assets), POM street / facade / roof materials, 15 G9 houses
// (HouseGenerator, modern era), Plattenbau blocks on the far hill, 16 allotment parcels with
// garden sheds, fences, hedges, raised beds, greenhouses, rain barrels and garden gnomes,
// G37 trees in autumn colors and instanced grass, cars (parked, crashed, police, burnt out),
// wheelie bins, a barricade, blood - and a horde of G32 procedural zombies that walk and shuffle
// (meshed once, rigged with procedural/creature_rig, skinned every frame from the zombie gait).
//
// Usage: fuhglgraphics_milmesgrund_demo [--prefix milmesgrund] [--width 1280] [--height 720]
//          [--frames 10] [--scale 0.75] [--res 1.0] [--zombies 60] [--only <shot>]
//          [--timelapse N] [--walk N] [--doy 288]
//   shots: sonnenaufgang, vormittag, regen, sonnenuntergang, nacht, gewitter
//   --timelapse N: N frames of one day (05:00 -> 05:00 the next morning) from the street camera
//                  with a weather schedule, written as <prefix>_tl_###.png
//   --walk N: N frames (12 fps) of the zombies walking toward the camera, <prefix>_walk_###.png
// Headless (surfaceless EGL) -> PNG. Exit code 2 when no headless GL context is available.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/procedural/grass.hpp>
#include <fuhglgraphics/procedural/hairgen.hpp>
#include <fuhglgraphics/procedural/building_materials.hpp>
#include <fuhglgraphics/procedural/creature_rig.hpp>
#include <fuhglgraphics/procedural/house.hpp>
#include <fuhglgraphics/procedural/mesh_builder.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>
#include <fuhglgraphics/procedural/period_props.hpp>
#include <fuhglgraphics/procedural/prop_asset.hpp>
#include <fuhglgraphics/procedural/street_assets.hpp>
#include <fuhglgraphics/procedural/street_materials.hpp>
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
    int walk = 0; // > 0: N frames of the zombies walking (12 fps), <prefix>_walk_###.png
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
        else if (is("--walk")) a.walk = std::atoi(argv[++i]);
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

using MB = pg::MeshBuilder;

Mat4 placeXf(const Vec3& p, float yaw, float tiltX = 0.f, float tiltZ = 0.f) {
    return fm::translate(p) * fm::rotateY(yaw) * fm::rotateX(tiltX) * fm::rotateZ(tiltZ);
}

// =========================================================================================
// Textures: sign images (clamped) and POM material sets (repeat, sRGB albedo)
// =========================================================================================
std::unique_ptr<fuhgl::Texture> makeTexture(int w, int h, const unsigned char* px, bool srgb, bool repeat) {
    constexpr fuhgl::gl::GLenum kSrgb8Alpha8 = 0x8C43; // GL_SRGB8_ALPHA8: albedo texels are sRGB
    auto t = std::make_unique<fuhgl::Texture>();
    if (!t->create(fuhgl::Texture::Target::Tex2D)) return t;
    t->bind();
    t->setImage2D(0, srgb ? kSrgb8Alpha8 : fuhgl::gl::GL_RGBA8, w, h, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px);
    t->generateMipmap();
    t->setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR_MIPMAP_LINEAR);
    t->setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    const auto wrap = repeat ? fuhgl::gl::GL_REPEAT : fuhgl::gl::GL_CLAMP_TO_EDGE;
    t->setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, wrap);
    t->setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, wrap);
    return t;
}

struct TexSet {
    std::shared_ptr<fuhgl::Texture> albedo, height, normal;
    float pom = 0.02f, rough = 0.85f;
};
TexSet makeSet(const pg::MaterialTextureSet& m) {
    TexSet s;
    s.albedo = makeTexture(m.size, m.size, m.albedo.data(), true, true);
    s.height = makeTexture(m.size, m.size, m.height.data(), false, true);
    s.normal = makeTexture(m.size, m.size, m.normal.data(), false, true);
    s.pom = m.parallaxScale;
    s.rough = m.roughness;
    return s;
}
void applySet(fuhglgraphics::scene::MeshEntry& e, const TexSet& s) {
    e.albedoTexture = s.albedo.get();
    e.normalMap = s.normal.get();
    e.heightMap = s.height.get(); // parallax occlusion mapping (height 1 = surface)
    e.parallaxScale = s.pom;
    e.parallaxLayers = 24;
    e.roughness = s.rough;
}

// =========================================================================================
// Zombie: human blueprint -> zombify -> surface ONCE in the rest pose -> rig (creature_rig):
// skin weights + the zombified gait; every frame the gait pose (optionally with arms
// reaching forward) is solved into joint rotations and the mesh is skinned (linear blend).
// =========================================================================================
struct ZombieRig {
    pg::Skeleton skel;
    pg::CreatureRig rig;
    pg::Gait gait;
    MD bind;
    fuhglgraphics::anim::SkinWeights skin;
    bool reach = false;
    int arm[2][4] = {{-1, -1, -1, -1}, {-1, -1, -1, -1}}; // shoulder, elbow, wrist, hand (L, R)
};

std::unique_ptr<ZombieRig> makeZombie(unsigned seed, pg::Sex sex, float age, int res, bool reach) {
    pg::HumanTraits t;
    t.sex = sex;
    t.ageYears = age;
    t.skinTone = 0.15f + 0.6f * static_cast<float>(seed % 7) / 6.f;
    t.hairTone = 0.1f + 0.2f * static_cast<float>(seed % 4);
    t.bodyFat = 0.12f + 0.12f * static_cast<float>(seed % 4);
    pg::HumanBlueprint bp = pg::deriveHumanBlueprint(t, seed);
    auto z = std::make_unique<ZombieRig>();
    z->skel = pg::buildHumanSkeleton(bp);
    pg::Anatomy an = pg::deriveHumanAnatomy(bp);
    pg::HumanLook look = pg::deriveHumanLook(t, seed);
    z->gait = pg::deriveHumanGait(bp);
    pg::ZombieParams zp;
    zp.seed = seed;
    zp.decay = 0.7f + 0.3f * static_cast<float>(seed % 5) / 4.f;
    pg::zombifySkeleton(z->skel, zp);
    an = pg::zombifyAnatomy(an, z->skel, zp);
    look = pg::zombifyLook(look, zp);
    z->gait = pg::zombifyGait(z->gait, zp);
    pg::SurfaceMasks surf = pg::extractSurface(z->skel, an, res, {1.f, 1.f, 1.f});
    pg::paintHuman(surf, z->skel, bp, look, an);
    pg::appendMesh(surf.mesh, pg::generateHair(z->skel, bp, look, an, {}, seed));
    z->bind = std::move(surf.mesh);
    z->rig = pg::buildRig(z->skel);
    z->skin = pg::computeSkinWeights(z->bind, z->skel, 0.35f * an.skinBlendK);
    z->reach = reach;
    auto idx = [&](const std::string& n) {
        for (int i = 0; i < static_cast<int>(z->skel.nodes.size()); ++i)
            if (z->skel.nodes[i].name == n) return i;
        return -1;
    };
    for (int sd = 0; sd < 2; ++sd) {
        const std::string suf = sd == 0 ? "L" : "R";
        z->arm[sd][0] = idx("shoulder" + suf);
        z->arm[sd][1] = idx("elbow" + suf);
        z->arm[sd][2] = idx("wrist" + suf);
        z->arm[sd][3] = idx("hand" + suf);
    }
    return z;
}

// joint positions at time t: the zombified gait (in place, +z = forward); `stride` scales the
// steps (1 = walking, small = shuffling on the spot); reaching zombies hold their arms forward
std::vector<Vec3> zombiePose(const ZombieRig& z, float t, float stride) {
    pg::Gait g = z.gait;
    g.strideLength *= stride;
    std::vector<Vec3> pose = pg::creatureGaitPose(z.skel, g, t, {});
    if (!z.reach) return pose;
    for (int sd = 0; sd < 2; ++sd) {
        const int s = z.arm[sd][0], e = z.arm[sd][1], w = z.arm[sd][2], h = z.arm[sd][3];
        if (s < 0 || e < 0 || w < 0 || h < 0) continue;
        const float sx = sd == 0 ? -1.f : 1.f;
        const float lu = fm::length(pose[e] - pose[s]);
        const float lf = fm::length(pose[w] - pose[e]);
        const float lh = fm::length(pose[h] - pose[w]);
        const float sway = 0.08f * std::sin(6.2831853f * g.cycleHz * t + sd * 1.7f); // the arms bob with the steps
        const Vec3 up = fm::normalize(Vec3{sx * 0.15f, (sd == 0 ? 0.05f : 0.2f) + sway, 1.f});
        const Vec3 fo = fm::normalize(Vec3{-sx * 0.1f, (sd == 0 ? -0.1f : 0.05f) - sway, 1.f});
        pose[e] = pose[s] + up * lu;
        pose[w] = pose[e] + fo * lf;
        pose[h] = pose[w] + fm::normalize(Vec3{0.f, -1.f, 0.7f}) * lh;
    }
    return pose;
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

    // --- POM material sets (procedural/street_materials + building_materials) -----------------
    using SS = pg::StreetSurface;
    std::vector<TexSet> streetTex(static_cast<std::size_t>(SS::Count));
    for (int i = 0; i < static_cast<int>(SS::Count); ++i)
        streetTex[static_cast<std::size_t>(i)] = makeSet(pg::makeStreetTextures(static_cast<SS>(i), 256, 7u + i));
    auto stex = [&](SS s) -> const TexSet& { return streetTex[static_cast<std::size_t>(s)]; };
    const TexSet plasterTex = makeSet(pg::makeFacadeTextures(pg::FacadeMaterial::Plaster, 256));
    const TexSet brickTex = makeSet(pg::makeFacadeTextures(pg::FacadeMaterial::Brick, 256));
    const TexSet concreteTex = makeSet(pg::makeFacadeTextures(pg::FacadeMaterial::Concrete, 256));
    std::vector<TexSet> roofTex; // per RoofMaterial (the generator resolves the covering)
    for (int i = 0; i < 6; ++i) roofTex.push_back(makeSet(pg::makeRoofTextures(static_cast<pg::RoofMaterial>(i), 256)));
    auto rtex = [&](pg::RoofMaterial m) { return &roofTex[static_cast<std::size_t>(m)]; };
    auto addTextured = [&](const std::string& name, const MD& md, const TexSet& ts, std::uint32_t mat, bool shadow = true) {
        scene::MeshEntry* e = addNode(name, md, ts.rough, mat, shadow);
        if (e) applySet(*e, ts);
        return e;
    };
    std::fprintf(stderr, "milmesgrund: material textures %.0f ms\n", ms());

    // --- street: asphalt (upper part) and granite setts (old lower part), granite curbs,
    //     concrete slab sidewalks - separate meshes with METRIC UVs for the POM sets ----------
    MB paint, props, metal, glass, darkM, foliage, blood, water, wood;
    {
        const fm::Noise an(77u);
        struct Prof { float u, y; int kind; }; // kind 0 road, 1 curb, 2 sidewalk, 3 verge
        std::vector<Prof> prof = {{-5.8f, 0.10f, 3}, {-5.4f, 0.14f, 2}, {-3.22f, 0.14f, 2}, {-3.1f, 0.14f, 1},
                                  {-3.1f, 0.0f, 0}};
        for (float u = -2.6f; u < 2.7f; u += 0.5f) prof.push_back({u, 0.f, 0});
        for (const Prof& p : std::vector<Prof>{{3.1f, 0.f, 0}, {3.1f, 0.14f, 1}, {3.22f, 0.14f, 2}, {5.4f, 0.14f, 2}, {5.8f, 0.10f, 3}})
            prof.push_back(p);
        std::vector<float> arc(prof.size(), 0.f); // arc length across the profile (u + curb faces)
        for (std::size_t c = 1; c < prof.size(); ++c)
            arc[c] = arc[c - 1] + std::hypot(prof[c].u - prof[c - 1].u, prof[c].y - prof[c - 1].y);
        // vertex color = tint over the texture: polished wheel tracks, gutter grime, dirt
        auto tint = [&](float u, float v, int kind) {
            const float n1 = an.fbm3(u * 0.6f, 0.f, v * 0.6f, 3), n2 = an.fbm3(u * 3.f, 1.f, v * 3.f, 2);
            float k = 0.92f + 0.22f * n1 + 0.08f * n2;
            if (kind == 0) {
                k *= 1.f + 0.12f * (1.f - sstep(0.25f, 0.6f, std::fabs(std::fabs(u) - 1.45f)));
                if (std::fabs(u) > 2.75f) k *= 0.78f;
            }
            if (kind == 3) return Vec3{0.55f, 0.6f, 0.4f} * k; // mossy edge
            return Vec3{k, k, k * 0.98f};
        };
        constexpr float kSettsFrom = -112.f; // the old street keeps its granite setts below
        MB asphalt, setts, curb, slabs;
        const float vStep = 0.5f;
        const int rows = static_cast<int>((70.f + 300.f) / vStep);
        for (int r = 0; r < rows; ++r) {
            const float va = 70.f - r * vStep, vb = va - vStep;
            for (std::size_t c = 0; c + 1 < prof.size(); ++c) {
                const Prof& p0 = prof[c];
                const Prof& p1 = prof[c + 1];
                const int kind = (p0.kind == 1 || p1.kind == 1) ? 1 : (p0.kind == 0 && p1.kind == 0) ? 0 : 2;
                MB& dst = kind == 1 ? curb : kind == 2 ? slabs : ((va + vb) * 0.5f > kSettsFrom ? asphalt : setts);
                const SS surf = kind == 1 ? SS::GraniteCurb : kind == 2 ? SS::ConcreteSlabs
                                                                       : ((va + vb) * 0.5f > kSettsFrom ? SS::Asphalt : SS::Cobblestone);
                const fm::Vec2 tile = pg::streetTileMeters(surf);
                const Vec3 a = S(p0.u, va, p0.y), b = S(p1.u, va, p1.y), e = S(p0.u, vb, p0.y), f = S(p1.u, vb, p1.y);
                Vec3 n = fm::cross(e - a, b - a);
                if (fm::length(n) < 1e-6f) continue;
                n = fm::normalize(n);
                if (n.y < -0.01f) n = n * -1.f;
                // curbs: u runs along the street (the 1 m stone), v across; the rest: u across, v along
                auto uv = [&](float s, float v, float& tu, float& tv) {
                    if (kind == 1) { tu = -v / tile.x; tv = s / tile.y; }
                    else { tu = s / tile.x; tv = -v / tile.y; }
                };
                const unsigned o = dst.vertexCount();
                const struct { Vec3 p; float s, v, u; int k; } q[4] = {
                    {a, arc[c], va, p0.u, p0.kind}, {b, arc[c + 1], va, p1.u, p1.kind},
                    {f, arc[c + 1], vb, p1.u, p1.kind}, {e, arc[c], vb, p0.u, p0.kind}};
                for (const auto& qq : q) {
                    float tu, tv;
                    uv(qq.s, qq.v, tu, tv);
                    dst.vertex(qq.p, n, tint(qq.u, qq.v, kind == 2 && qq.k == 3 ? 3 : kind), tu, tv);
                }
                const Vec3 cr = fm::cross(b - a, f - a);
                if (fm::dot(cr, n) >= 0.f) dst.data.indices.insert(dst.data.indices.end(), {o, o + 1, o + 2, o, o + 2, o + 3});
                else dst.data.indices.insert(dst.data.indices.end(), {o, o + 2, o + 1, o, o + 3, o + 2});
            }
        }
        addTextured("street_asphalt", asphalt.data, stex(SS::Asphalt), 3, false);
        addTextured("street_setts", setts.data, stex(SS::Cobblestone), 3, false);
        addTextured("street_curbs", curb.data, stex(SS::GraniteCurb), 33, true);
        addTextured("sidewalks", slabs.data, stex(SS::ConcreteSlabs), 3, false);
        // crosswalk at the bus stop (worn paint), lane edge lines, manholes, storm drains
        for (int s = 0; s < 7; ++s) {
            const float u = -2.55f + s * 0.85f;
            for (float v = -17.6f; v > -21.5f; v -= 0.5f) {
                const Vec3 a = S(u, v, 0.012f), b = S(u + 0.45f, v, 0.012f), c = S(u + 0.45f, v - 0.5f, 0.012f), e = S(u, v - 0.5f, 0.012f);
                paint.quad(a, e, c, b, Vec3{0.78f, 0.78f, 0.74f} * (0.8f + 0.2f * hash01(s * 41u + static_cast<unsigned>(-v * 4.f))));
            }
        }
        for (float v = 60.f; v > kSettsFrom; v -= 9.f) // dashed center line, only on the new asphalt
            for (float dv = 0.f; dv < 3.f; dv += 0.5f) {
                const float va = v - dv, vb = va - 0.5f;
                if (va < -17.f && va > -22.f) continue;
                paint.quad(S(-0.06f, va, 0.01f), S(-0.06f, vb, 0.01f), S(0.06f, vb, 0.01f), S(0.06f, va, 0.01f), {0.7f, 0.7f, 0.66f});
            }
        for (float v = 8.f; v > -260.f; v -= 37.f) {
            const Vec3 c = S(0.6f, v, 0.008f);
            darkM.cylinder(c, c + Vec3{0.f, 0.01f, 0.f}, 0.32f, 0.32f, 16, {0.05f, 0.05f, 0.05f});
            metal.cylinder(c + Vec3{0.f, 0.011f, 0.f}, c + Vec3{0.f, 0.016f, 0.f}, 0.26f, 0.26f, 16, {0.16f, 0.15f, 0.14f});
        }
        for (float v = 2.f; v > -260.f; v -= 24.f)
            for (float sx : {-1.f, 1.f}) {
                const Vec3 c = S(sx * 2.85f, v, 0.006f);
                darkM.box(c, {0.2f, 0.01f, 0.32f}, {0.04f, 0.04f, 0.045f});
                for (int g = 0; g < 5; ++g) metal.box(c + Vec3{0.f, 0.012f, -0.24f + g * 0.12f}, {0.19f, 0.004f, 0.02f}, {0.12f, 0.12f, 0.12f});
            }
    }

    // --- library assets: everything below goes into one StreetAsset (one draw per slot) ------------
    pg::StreetAsset street;
    std::map<const fuhgl::Texture*, MB> signMeshes; // textured sign faces, one draw per sign texture
    using LK = pg::StreetLightHint::Kind;
    auto place = [&](pg::StreetAsset a, const Mat4& xf, const fuhgl::Texture* signTex = nullptr) {
        MD& t = a.slot(pg::StreetSlot::Textured);
        if (signTex && !t.vertices.empty()) {
            MB& m = signMeshes[signTex];
            m.transform = xf;
            m.append(t);
            t = MD{};
        }
        pg::appendStreetAsset(street, a, xf);
    };
    auto moveSlot = [](pg::StreetAsset& a, pg::StreetSlot from, pg::StreetSlot to) {
        MB m;
        m.data = std::move(a.slot(to));
        m.append(a.slot(from));
        a.slot(to) = std::move(m.data);
        a.slot(from) = MD{};
    };
    // cars: lights only where the story needs them (crashed car: hazards, police: beacons + headlights)
    auto placeCar = [&](const pg::CarParams& cp, const Mat4& xf, bool lightsOn, bool hazard) {
        pg::StreetAsset a = pg::generateCar(cp);
        if (!hazard) moveSlot(a, pg::StreetSlot::Signal, pg::StreetSlot::Paint);
        if (!lightsOn) {
            moveSlot(a, pg::StreetSlot::HeadLight, pg::StreetSlot::Chrome);
            moveSlot(a, pg::StreetSlot::TailLight, pg::StreetSlot::Paint);
        }
        a.lights.erase(std::remove_if(a.lights.begin(), a.lights.end(),
                                      [&](const pg::StreetLightHint& h) {
                                          return (h.kind == LK::Hazard && !hazard) || (h.kind == LK::Headlight && !lightsOn);
                                      }),
                       a.lights.end());
        place(std::move(a), xf);
    };
    std::vector<std::unique_ptr<fuhgl::Texture>> textures;
    auto signTexture = [&](const pg::SignImage& img) {
        textures.push_back(makeTexture(img.width, img.height, img.rgba.data(), true, false));
        return textures.back().get();
    };

    // --- street lamps --------------------------------------------------------------------------
    struct Lamp { Vec3 pos; bool broken; float flicker; };
    std::vector<Lamp> lamps;
    {
        int k = 0;
        for (float v = 26.f; v > -250.f; v -= 23.f, ++k) {
            const float side = (k % 2 == 0) ? 1.f : -1.f;
            const bool crashed = side > 0.f && std::fabs(v - (-43.f)) < 6.f;
            pg::StreetLampParams lp;
            lp.broken = crashed;
            lp.tilt = crashed ? side * 0.32f : 0.f;
            const float yaw = streetYaw(v) + (side > 0.f ? 0.f : 3.1415926f);
            place(pg::generateStreetLamp(lp), placeXf(S(side * 5.05f, v, 0.14f), yaw));
        }
    }

    // --- signs: street name, zone 30, warning, allotment gate, bus stop ---------------------------
    {
        pg::SignStyle st;
        st.scale = 5;
        const fuhgl::Texture* nameTex = signTexture(pg::makeTextSign("Am Milmesgrund", st));
        place(pg::generateSignPost(1.25f, 0.2f, 0, 2.65f, true), placeXf(S(-5.15f, 22.f, 0.14f), streetYaw(22.f)), nameTex);
        const fuhgl::Texture* zoneTex = signTexture(pg::makeRoundSign("30", 128));
        place(pg::generateSignPost(0.6f, 0.6f, 1, 2.2f, false), placeXf(S(5.0f, 24.f, 0.14f), streetYaw(24.f)), zoneTex);
        place(pg::generateSignPost(0.6f, 0.6f, 1, 2.2f, false), placeXf(S(-5.0f, -128.f, 0.14f), streetYaw(-128.f)), zoneTex);
        const fuhgl::Texture* warnTex = signTexture(pg::makeTriangleSign("!", 128));
        place(pg::generateSignPost(0.9f, 0.9f, 2, 2.1f, false), placeXf(S(-5.0f, -84.f, 0.14f), streetYaw(-84.f)), warnTex);
        pg::SignStyle hs;
        hs.background = {0.95f, 0.78f, 0.05f};
        hs.foreground = {0.05f, 0.3f, 0.15f};
        hs.scale = 3;
        const fuhgl::Texture* stopTex = signTexture(pg::makeBusStopSign(128));
        const fuhgl::Texture* kgvTex = [&] {
            pg::SignStyle ks;
            ks.background = {0.30f, 0.18f, 0.09f};
            ks.foreground = {0.93f, 0.88f, 0.70f};
            ks.scale = 4;
            ks.border = 4;
            return signTexture(pg::makeTextSign("KGV Milmesgrund e.V.", ks));
        }();
        // allotment gate: two posts, the club board (faces the street, -x), one wing hanging open
        const float gv = -14.f;
        const Vec3 p0 = P(L, kGardenU0 - 0.2f, gv + 1.6f), p1 = P(L, kGardenU0 - 0.2f, gv - 1.6f);
        wood.post(p0.x, p0.z, p0.y, p0.y + 2.7f, 0.08f, 0.08f, {0.28f, 0.18f, 0.1f});
        wood.post(p1.x, p1.z, p1.y, p1.y + 2.7f, 0.08f, 0.08f, {0.28f, 0.18f, 0.1f});
        const Vec3 c = (p0 + p1) * 0.5f + Vec3{-0.1f, 2.45f, 0.f};
        const float hw = 1.55f, hh = 0.2f;
        signMeshes[kgvTex].quadUV(c + Vec3{-0.03f, -hh, -hw}, c + Vec3{-0.03f, -hh, hw}, c + Vec3{-0.03f, hh, hw},
                                  c + Vec3{-0.03f, hh, -hw}, {1.f, 1.f, 1.f}, 0.f, 0.f, 1.f, 1.f);
        wood.box(c + Vec3{0.02f, 0.f, 0.f}, {0.04f, hh + 0.04f, hw + 0.06f}, {0.25f, 0.16f, 0.09f});
        wood.transform = placeXf(p0 + Vec3{0.f, 0.f, -0.1f}, -1.2f);
        for (int s = 0; s < 9; ++s) wood.post(0.f, -0.08f - s * 0.16f, 0.05f, 1.15f, 0.03f, 0.05f, {0.45f, 0.36f, 0.25f});
        wood.box({0.f, 0.35f, -0.75f}, {0.025f, 0.04f, 0.75f}, {0.45f, 0.36f, 0.25f});
        wood.box({0.f, 0.95f, -0.75f}, {0.025f, 0.04f, 0.75f}, {0.45f, 0.36f, 0.25f});
        wood.transform = Mat4{};
        // bus stop on the right sidewalk (shelter with bench, bin, round "H" sign, roof light)
        place(pg::generateBusShelter(3u), placeXf(S(4.75f, -24.f, 0.14f), streetYaw(-24.f)), stopTex);
        (void)hs;
    }

    // --- street furniture: advertising pillar, recycling point, benches, bollards, hydrants,
    //     bike stand, roadworks ----------------------------------------------------------------------
    {
        const float kQ = 1.5707963f;
        place(pg::generateAdvertisingPillar(5u), placeXf(S(-4.35f, -14.5f, 0.14f), streetYaw(-14.5f) + 0.4f));
        {   // recycling point between two houses on the left: concrete pad + glass/paper containers
            const Vec3 p = P(L, -8.6f, -39.f);
            props.box(p + Vec3{0.f, 0.02f, 0.f}, {1.6f, 0.08f, 3.0f}, {0.42f, 0.41f, 0.39f});
            place(pg::generateRecyclingContainers(9u), placeXf(p + Vec3{0.f, 0.1f, 0.f}, streetYaw(-39.f) + kQ));
        }
        place(pg::generateBench(2u), placeXf(S(4.85f, -8.f, 0.14f), streetYaw(-8.f) - kQ));
        place(pg::generateBench(4u), placeXf(S(-4.85f, -66.f, 0.14f), streetYaw(-66.f) + kQ));
        for (float dv : {-1.2f, 0.f, 1.2f}) place(pg::generateBollard(), placeXf(S(5.55f, -14.f + dv, 0.14f), 0.f));
        for (float v : {-17.3f, -21.8f})
            for (float sx : {-1.f, 1.f}) place(pg::generateBollard(), placeXf(S(sx * 3.45f, v, 0.14f), 0.f));
        place(pg::generateHydrant(), placeXf(S(-4.95f, -60.f, 0.14f), streetYaw(-60.f) + kQ));
        place(pg::generateHydrant(), placeXf(S(4.95f, -141.f, 0.14f), streetYaw(-141.f) - kQ));
        place(pg::generateBikeStand(4), placeXf(S(4.6f, -30.f, 0.14f), streetYaw(-30.f) + kQ));
        {   // roadworks on the left lane: open manhole fenced in with barriers
            const float v = -88.f, yaw = streetYaw(v);
            const Vec3 c = S(-1.7f, v);
            darkM.cylinder(c + Vec3{0.f, 0.005f, 0.f}, c + Vec3{0.f, 0.012f, 0.f}, 0.33f, 0.33f, 16, {0.01f, 0.01f, 0.01f});
            metal.cylinder(c + Vec3{0.75f, 0.f, 0.3f}, c + Vec3{0.75f, 0.02f, 0.3f}, 0.3f, 0.3f, 16, {0.16f, 0.15f, 0.14f}); // lid
            place(pg::generateConstructionBarrier(2.f), placeXf(c + Vec3{0.f, 0.f, 1.1f}, yaw));
            place(pg::generateConstructionBarrier(2.f), placeXf(c + Vec3{0.f, 0.f, -1.1f}, yaw + 3.1415926f));
            place(pg::generateConstructionBarrier(2.f), placeXf(c + Vec3{1.1f, 0.f, 0.f}, yaw + kQ));
        }
    }

    // --- houses (HouseGenerator, modern era): plaster / brick facades + tile / slate roofs with POM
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
        auto attach = [&](scene::MeshComponent& mc, const MD& md, float rough, std::uint32_t mat, const TexSet* ts) -> scene::MeshEntry* {
            if (md.vertices.empty()) return nullptr;
            scene::MeshEntry& e = mc.addMesh(upMesh(md));
            e.roughness = rough;
            e.materialId = mat;
            if (ts) applySet(e, *ts);
            return &e;
        };
        auto windows = [&](scene::MeshComponent& mc, const MD& lit, const MD& dark, const Vec3& albedo) {
            for (int g = 0; g < 2; ++g)
                if (scene::MeshEntry* e = attach(mc, g ? lit : dark, 0.05f, 9, nullptr)) {
                    e->albedo = albedo;
                    e->metallic = 0.6f;
                    e->castShadow = false;
                    if (g) litWindows.push_back(e);
                }
        };
        int idx = 0;
        for (const HouseSite& s : sites) {
            pg::HouseGenerator::Params hp = pg::HouseGenerator::randomParams(pg::HouseStyle::Town, 12.f, s.seed, ctx);
            hp.width = s.w;
            hp.depth = s.d;
            hp.floors = s.floors;
            hp.interior = false;
            hp.facade = idx % 4 == 3 ? pg::FacadeMaterial::Brick : pg::FacadeMaterial::Plaster;
            pg::HouseMesh hm = hg.generate(hp);
            const bool brick = hp.facade == pg::FacadeMaterial::Brick;
            tintMesh(hm.walls, brick ? Vec3{0.95f, 0.9f, 0.88f} : s.color * 1.12f, 0.25f);
            tintMesh(hm.roof, idx % 3 == 0 ? Vec3{0.8f, 0.82f, 0.86f} : Vec3{0.95f, 0.9f, 0.88f}, 0.f);
            tintMesh(hm.doors, {0.32f, 0.22f, 0.14f}, 0.f);
            MD lit, dark;
            splitGlass(hm.glass, s.seed, 0.45f, lit, dark);
            scene::Node& n = world.createChild("house" + std::to_string(idx));
            n.translation = S(s.u, s.v) + Vec3{0.f, s.y - streetY(s.v) - 0.15f, 0.f};
            n.rotation = fm::fromAxisAngle(s.yaw, {0.f, 1.f, 0.f});
            auto& mc = n.attach<scene::MeshComponent>();
            attach(mc, hm.walls, 0.85f, 5, brick ? &brickTex : &plasterTex);
            attach(mc, hm.details, 0.7f, 8, nullptr);
            attach(mc, hm.roof, 0.6f, 6, rtex(hm.spec.roofMaterial));
            attach(mc, hm.doors, 0.6f, 8, nullptr);
            windows(mc, lit, dark, {0.45f, 0.5f, 0.55f});
            ++idx;
        }
        // Plattenbau blocks on the far hill (WBS 70 style: long, five storeys, flat roof)
        for (int b = 0; b < 4; ++b) {
            pg::HouseGenerator::Params hp = pg::HouseGenerator::randomParams(pg::HouseStyle::Highrise, 30.f, 900u + b, ctx);
            hp.width = 42.f + 8.f * b;
            hp.depth = 12.f;
            hp.floors = 5 + (b % 2) * 1;
            hp.interior = false;
            hp.facade = pg::FacadeMaterial::Concrete;
            pg::HouseMesh hm = hg.generate(hp);
            tintMesh(hm.walls, b % 2 ? Vec3{1.0f, 0.97f, 0.9f} : Vec3{0.9f, 0.93f, 0.96f}, 0.1f);
            MD lit, dark;
            splitGlass(hm.glass, 77u + b, 0.35f, lit, dark);
            const float u = -70.f + 48.f * b, v = -330.f - 14.f * (b % 2);
            scene::Node& n = world.createChild("platte" + std::to_string(b));
            n.translation = {u + streetX(v), L.height(u + streetX(v), v) - 0.5f, v};
            n.rotation = fm::fromAxisAngle(0.15f * (b - 1.5f), {0.f, 1.f, 0.f});
            auto& mc = n.attach<scene::MeshComponent>();
            attach(mc, hm.walls, 0.85f, 5, &concreteTex);
            attach(mc, hm.details, 0.85f, 5, nullptr);
            attach(mc, hm.roof, 0.85f, 6, rtex(hm.spec.roofMaterial));
            attach(mc, hm.doors, 0.85f, 5, nullptr);
            windows(mc, lit, dark, {0.4f, 0.45f, 0.5f});
        }
    }
    std::fprintf(stderr, "milmesgrund: %zu houses + 4 blocks %.0f ms\n", sites.size(), ms());

    // --- front gardens: paver driveways, hedges, wheelie bins, mailboxes ----------------------------
    MD binMesh;
    {
        pg::ModernPropParams bp;
        bp.kind = pg::ModernPropKind::WheelieBin;
        bp.seed = 3;
        bp.wear = 0.5f;
        pg::ModernPropData pd;
        if (pg::generateModernProp(bp, pd)) pg::bakeProp(pd, 0, binMesh);
    }
    MB binsGrey, binsBlue, binsYellow, binsBrown, pavers, gravel;
    // ground-hugging strip with metric UVs: (u0..u1) x (v0..v1) on the terrain + lift
    auto groundStrip = [&](MB& dst, float u0, float u1, float v0, float v1, float lift, const fm::Vec2& tile, float shade) {
        const int nu = std::max(1, static_cast<int>(std::fabs(u1 - u0) / 0.5f)), nv = std::max(1, static_cast<int>(std::fabs(v1 - v0) / 0.5f));
        const unsigned o = dst.vertexCount();
        for (int j = 0; j <= nv; ++j)
            for (int i = 0; i <= nu; ++i) {
                const float u = u0 + (u1 - u0) * i / nu, v = v0 + (v1 - v0) * j / nv;
                const Vec3 p = P(L, u, v, lift);
                const float e = 0.25f;
                const Vec3 n = fm::normalize(Vec3{L.heightUV(u - e, v) - L.heightUV(u + e, v), 2.f * e, L.heightUV(u, v - e) - L.heightUV(u, v + e)});
                const float k = shade * (0.9f + 0.2f * hash01(static_cast<unsigned>(i * 7 + j * 131) + o));
                dst.vertex(p, n, {k, k, k}, u / tile.x, -v / tile.y);
            }
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i) {
                const unsigned a = o + static_cast<unsigned>(j * (nu + 1) + i), b = a + 1, c = a + nu + 1, d = c + 1;
                // keep the face up whatever the strip's orientation
                const Vec3 pa{dst.data.vertices[a * 11], dst.data.vertices[a * 11 + 1], dst.data.vertices[a * 11 + 2]};
                const Vec3 pb{dst.data.vertices[b * 11], dst.data.vertices[b * 11 + 1], dst.data.vertices[b * 11 + 2]};
                const Vec3 pc{dst.data.vertices[c * 11], dst.data.vertices[c * 11 + 1], dst.data.vertices[c * 11 + 2]};
                if (fm::cross(pb - pa, pc - pa).y < 0.f) dst.data.indices.insert(dst.data.indices.end(), {a, b, c, b, d, c});
                else dst.data.indices.insert(dst.data.indices.end(), {a, c, b, b, c, d});
            }
    };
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
    const fm::Vec2 paverTile = pg::streetTileMeters(SS::BlockPavers), gravelTile = pg::streetTileMeters(SS::Gravel);
    for (const HouseSite& s : sites) {
        const float side = s.left ? -1.f : 1.f; // side of the street
        const float uf = side * 6.1f;           // property line just behind the sidewalk
        // driveway (block pavers) from the sidewalk to the house, garden path (gravel) to the door
        const float dv = s.v + s.w * 0.5f + 2.2f;
        const float uh = s.u - side * (s.d * 0.5f - 0.2f);
        groundStrip(pavers, side * 5.75f, uh, dv + 1.35f, dv - 1.35f, 0.035f, paverTile, 0.95f);
        groundStrip(gravel, side * 5.75f, uh, s.v + 0.6f, s.v - 0.6f, 0.03f, gravelTile, 1.f);
        // hedge along the property line, with a gap for the driveway / path
        for (float v = s.v + s.w * 0.5f + 4.f; v > s.v - s.w * 0.5f - 4.f; v -= 1.2f) {
            if (std::fabs(v - dv) < 1.8f) continue;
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
            dst->transform = fallen ? placeXf(p + Vec3{0.f, 0.32f, 0.f}, uni(rng) * 6.28f, 1.5707f)
                                    : placeXf(p, (s.left ? 1.57f : -1.57f) + 0.3f * (uni(rng) - 0.5f));
            dst->append(binMesh);
            dst->transform = Mat4{};
        }
        // mailbox at the garden gate, slot toward the street
        place(pg::generateMailbox(s.left ? Vec3{0.45f, 0.46f, 0.48f} : Vec3{0.12f, 0.22f, 0.12f}),
              placeXf(P(L, uf, s.v + 0.9f), streetYaw(s.v) + (s.left ? 1.5707963f : -1.5707963f)));
    }

    // --- allotment gardens "Milmesgrund" ------------------------------------------------------------
    std::vector<Vec3> fruitTrees;
    {
        // gravel main path through the colony and the access path from the gate
        groundStrip(gravel, kPathU - 1.3f, kPathU + 1.3f, kGardenV0 + 2.f, kGardenV1 - 1.f, 0.03f, gravelTile, 1.f);
        groundStrip(gravel, 5.7f, kPathU - 1.3f, -12.9f, -15.1f, 0.03f, gravelTile, 1.f);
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
                // picket fence toward the path (4 terrain-following sections, gate in the 2nd),
                // wire-fence posts on the other sides
                const float fu = row == 0 ? u1 : u0;
                for (int sct = 0; sct < 4; ++sct) {
                    const float sv = v0 - 0.2f - sct * 3.45f;
                    const float gate = 6.8f - sct * 3.45f;
                    place(pg::generatePicketFence(3.45f, 0.95f, gate > 0.f && gate < 3.45f ? gate : -1.f, ps + sct),
                          fm::translate(P(L, fu, sv)) * fm::rotateY(1.5707963f));
                }
                for (float v : {v0 - 0.1f, v1 + 0.1f})
                    for (float u = u0; u <= u1; u += 2.5f) {
                        const Vec3 p = P(L, u, v);
                        metal.post(p.x, p.z, p.y, p.y + 1.1f, 0.025f, 0.025f, {0.25f, 0.3f, 0.22f});
                        if (u + 2.5f <= u1) // the wire mesh between the posts (thin, dark)
                            metal.cylinder(p + Vec3{0.f, 1.0f, 0.f}, P(L, u + 2.5f, v, 1.0f), 0.006f, 0.006f, 4, {0.2f, 0.22f, 0.2f}, false);
                    }
                // the shed (Laube), door toward the path
                const float su = row == 0 ? u0 + 3.2f : u1 - 3.2f, sv = v0 - 3.5f;
                const Vec3 sp = P(L, su, sv);
                const float yaw = row == 0 ? 1.5707963f : -1.5707963f;
                pg::GardenShedParams gp;
                gp.wallColor = shedColors[parcel % 6];
                gp.seed = ps;
                gp.ruined = hash01(ps + 9u) < 0.15f;
                gp.litWindow = !gp.ruined && hash01(ps + 3u) < 0.45f;
                gp.veranda = hash01(ps + 21u) < 0.7f;
                const Mat4 shedXf = placeXf(sp, yaw);
                place(pg::generateGardenShed(gp), shedXf);
                place(pg::generateRainBarrel(ps), shedXf * fm::translate({2.05f, 0.f, -1.55f}));
                // raised beds, compost, greenhouse, gnomes, clothesline, fruit trees
                const float bu = row == 0 ? u0 + 8.5f : u1 - 8.5f;
                for (int b = 0; b < 2; ++b) place(pg::generateRaisedBed(ps + b * 7u), placeXf(P(L, bu, v0 - 6.f - b * 3.f), 0.f));
                if (hash01(ps + 5u) < 0.5f) place(pg::generateGreenhouse(ps), placeXf(P(L, row == 0 ? u1 - 3.f : u0 + 3.f, v1 + 3.f), 0.f));
                else place(pg::generateCompostBin(ps), placeXf(P(L, row == 0 ? u1 - 2.f : u0 + 2.f, v1 + 1.5f), 0.3f));
                const int gnomes = static_cast<int>(hash01(ps + 7u) * 3.f);
                for (int g = 0; g < gnomes; ++g)
                    place(pg::generateGardenGnome(ps + g), placeXf(P(L, su + (row == 0 ? 2.3f : -2.3f), sv - 1.f - g * 0.5f), yaw));
                if (hash01(ps + 11u) < 0.6f) { // clothesline with a forgotten sheet
                    const Vec3 a = P(L, bu, v0 - 1.f), b = P(L, bu, v1 + 1.f);
                    metal.post(a.x, a.z, a.y, a.y + 1.9f, 0.03f, 0.03f, {0.5f, 0.5f, 0.5f});
                    metal.post(b.x, b.z, b.y, b.y + 1.9f, 0.03f, 0.03f, {0.5f, 0.5f, 0.5f});
                    metal.cylinder(a + Vec3{0.f, 1.85f, 0.f}, b + Vec3{0.f, 1.85f, 0.f}, 0.006f, 0.006f, 4, {0.8f, 0.8f, 0.8f}, false);
                    const Vec3 m = (a + b) * 0.5f;
                    props.box(m + Vec3{0.f, 1.35f, 1.f}, {0.01f, 0.5f, 0.7f}, {0.85f, 0.84f, 0.8f});
                }
                fruitTrees.push_back(P(L, row == 0 ? u0 + 11.f : u1 - 11.f, v1 + 4.f + 3.f * hash01(ps + 13u)));
                if (hash01(ps + 17u) < 0.5f) fruitTrees.push_back(P(L, row == 0 ? u0 + 2.5f : u1 - 2.5f, v1 + 2.5f));
            }
        std::fprintf(stderr, "milmesgrund: %d allotment parcels\n", parcel);
    }
    addTextured("driveways", pavers.data, stex(SS::BlockPavers), 3, false);
    addTextured("gravel", gravel.data, stex(SS::Gravel), 1, false);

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

    // --- cars (procedural::generateCar) ----------------------------------------------------------
    Vec3 burningCar, crashCar;
    {
        const Vec3 colors[] = {{0.55f, 0.05f, 0.04f}, {0.12f, 0.2f, 0.42f}, {0.7f, 0.7f, 0.72f}, {0.08f, 0.08f, 0.09f},
                               {0.85f, 0.85f, 0.83f}, {0.25f, 0.35f, 0.22f}, {0.45f, 0.4f, 0.32f}, {0.55f, 0.75f, 0.85f}};
        using CB = pg::CarBody;
        // parked along the right curb
        const float parkedV[] = {-3.f, -10.f, -33.f, -58.f, -72.f, -80.f, -125.f, -133.f, -150.f, -205.f};
        int k = 0;
        for (float v : parkedV) {
            const CB kinds[] = {CB::Hatchback, CB::Estate, CB::Sedan, CB::Compact, CB::Van};
            pg::CarParams cp;
            cp.body = k == 3 ? CB::Compact : kinds[(k * 3) % 5];
            cp.color = k == 3 ? Vec3{0.55f, 0.72f, 0.80f} : colors[k % 8];
            cp.seed = 40u + k;
            cp.driverDoor = k == 5 ? 1.1f : 0.f;
            cp.roofRack = k == 1 || k == 7;
            const float yaw = streetYaw(v) + 3.1415926f + 0.04f * (uni(rng) - 0.5f);
            placeCar(cp, placeXf(S(2.05f, v), yaw), false, false);
            ++k;
        }
        {   // left side: an estate and a hatchback with the driver door open
            pg::CarParams cp;
            cp.body = CB::Estate;
            cp.color = colors[6];
            cp.seed = 71u;
            placeCar(cp, placeXf(S(-2.05f, -112.f), streetYaw(-112.f)), false, false);
            cp.body = CB::Hatchback;
            cp.color = colors[1];
            cp.seed = 72u;
            cp.driverDoor = 0.9f;
            placeCar(cp, placeXf(S(-2.05f, -160.f), streetYaw(-160.f) + 0.05f), false, false);
        }
        {   // crashed into the lamp at v = -43: front crumpled, driver door open, hazard lights on
            crashCar = S(3.2f, -41.5f);
            pg::CarParams cp;
            cp.body = CB::Sedan;
            cp.color = colors[2];
            cp.seed = 73u;
            cp.driverDoor = 1.25f;
            cp.crumple = 0.45f;
            placeCar(cp, placeXf(crashCar, streetYaw(-41.f) + 0.75f), true, true);
        }
        {   // police car across the left lane, both doors open, blue lights, headlights on
            pg::CarParams cp;
            cp.body = CB::Estate;
            cp.police = true;
            cp.seed = 74u;
            cp.driverDoor = 1.3f;
            cp.passengerDoor = 1.1f;
            placeCar(cp, placeXf(S(-0.6f, -63.f), streetYaw(-63.f) + 1.2f), true, false);
        }
        {   // burnt-out car in the middle of the road (burns on through the day)
            burningCar = S(0.4f, -101.f);
            pg::CarParams cp;
            cp.body = CB::Hatchback;
            cp.burnt = true;
            cp.seed = 75u;
            placeCar(cp, placeXf(burningCar, streetYaw(-101.f) - 0.35f), false, false);
        }
        // barricade across the road at the bend: pallets, planks, oil drums, tyres, a barrier
        place(pg::generateBarricade(9.f, 11u), placeXf(S(0.5f, -186.f), streetYaw(-186.f)));
        {
            const Vec3 d = S(1.9f, -184.5f);
            props.cylinder(d, d + Vec3{0.f, 0.88f, 0.f}, 0.29f, 0.29f, 16, {0.45f, 0.18f, 0.08f}); // the fire drum
        }
        place(pg::generateConstructionBarrier(2.2f), placeXf(S(-1.5f, -189.f), streetYaw(-189.f)));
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
            const unsigned o = blood.vertexCount();
            blood.vertex(c, {0.f, 1.f, 0.f}, {0.22f, 0.01f, 0.01f}, 0.f, 0.f);
            for (int i = 0; i <= segs; ++i) {
                const float a = 6.2831853f * i / segs;
                const float rr = r * (0.6f + 0.5f * hash01(static_cast<unsigned>(u * 1000.f + v * 77.f) + i * 13u));
                blood.vertex(c + Vec3{std::cos(a) * rr, 0.f, std::sin(a) * rr}, {0.f, 1.f, 0.f}, {0.14f, 0.008f, 0.008f}, 0.f, 0.f);
            }
            for (int i = 0; i < segs; ++i)
                blood.data.indices.insert(blood.data.indices.end(), {o, o + 2 + static_cast<unsigned>(i), o + 1 + static_cast<unsigned>(i)});
        };
        for (int i = 0; i < 14; ++i) pool(1.2f - i * 0.35f + 0.2f * uni(rng), -40.f - i * 0.9f, 0.18f + 0.1f * uni(rng), 10);
        pool(-1.2f, -44.5f, 1.1f, 18);
        pool(-0.5f, -66.f, 0.9f, 18);
        pool(2.f, -12.f, 0.6f, 14);
        pool(-4.2f, -24.f, 0.5f, 12);
        for (int i = 0; i < 25; ++i) pool(-3.f + 6.f * uni(rng), -5.f - 200.f * uni(rng), 0.1f + 0.25f * uni(rng), 8);
        // scattered stuff: cardboard boxes, newspapers, suitcases, fallen leaves in the gutters
        for (int i = 0; i < 18; ++i) {
            const float u = -4.5f + 9.f * uni(rng), v = -10.f - 170.f * uni(rng);
            const Vec3 p = S(u, v, std::fabs(u) > 3.1f ? 0.14f : 0.f);
            props.transform = placeXf(p, uni(rng) * 6.28f);
            if (i % 3 == 0) props.box({0.f, 0.2f, 0.f}, {0.3f, 0.2f, 0.25f}, {0.55f, 0.42f, 0.26f});
            else if (i % 3 == 1) props.box({0.f, 0.005f, 0.f}, {0.22f, 0.004f, 0.3f}, {0.8f, 0.8f, 0.76f});
            else props.box({0.f, 0.12f, 0.f}, {0.35f, 0.12f, 0.1f}, {0.1f, 0.12f, 0.2f});
            props.transform = Mat4{};
        }
        for (int i = 0; i < 900; ++i) {
            const float side = uni(rng) < 0.5f ? -1.f : 1.f;
            const float u = side * (2.6f + 0.5f * uni(rng)) + (uni(rng) < 0.25f ? (uni(rng) - 0.5f) * 4.f : 0.f);
            const float v = 40.f - 260.f * uni(rng);
            const Vec3 p = S(u, v, 0.004f + 0.002f * uni(rng));
            const Vec3 c = mix(Vec3{0.45f, 0.2f, 0.05f}, Vec3{0.6f, 0.45f, 0.1f}, uni(rng)) * (0.6f + 0.4f * uni(rng));
            props.transform = placeXf(p, uni(rng) * 6.28f);
            props.box({0.f, 0.f, 0.f}, {0.04f + 0.03f * uni(rng), 0.002f, 0.025f + 0.02f * uni(rng)}, c);
            props.transform = Mat4{};
        }
    }

    // --- light hints of the library assets -> lamps, blinkers, shed windows ----------------------
    struct Blinker { Vec3 pos; Vec3 color; int kind; }; // kind 0 hazard, 1 police blue, 2 headlights
    std::vector<Blinker> blinkers;
    struct Shed { Vec3 window; bool lit; };
    std::vector<Shed> sheds;
    for (const pg::StreetLightHint& h : street.lights) {
        switch (h.kind) {
            case LK::Lamp: lamps.push_back({h.position, false, 1.f}); break;
            case LK::Hazard: blinkers.push_back({h.position, h.color, 0}); break;
            case LK::Beacon: blinkers.push_back({h.position, h.color, 1}); break;
            case LK::Headlight: blinkers.push_back({h.position, h.direction, 2}); break;
            case LK::Window: sheds.push_back({h.position, true}); break;
            default: break;
        }
    }

    // --- upload the batched meshes ------------------------------------------------------------------
    auto entry = [&](const std::string& name, const MD& md, float rough, std::uint32_t mat, bool shadow = true) {
        return addNode(name, md, rough, mat, shadow);
    };
    entry("paint", paint.data, 0.5f, 3, false);
    entry("props", props.data, 0.75f, 33);
    if (scene::MeshEntry* e = entry("metal", metal.data, 0.35f, 34)) e->metallic = 0.3f;
    if (scene::MeshEntry* e = entry("glass", glass.data, 0.04f, 9, false)) {
        e->metallic = 0.7f;
        e->albedo = {0.35f, 0.38f, 0.42f};
    }
    entry("dark", darkM.data, 0.6f, 33);
    if (scene::MeshEntry* e = entry("foliage", foliage.data, 0.9f, 31)) e->subsurface = 0.3f;
    if (scene::MeshEntry* e = entry("blood", blood.data, 0.2f, 36, false)) e->metallic = 0.f;
    if (scene::MeshEntry* e = entry("brook", water.data, 0.03f, 37, false)) e->metallic = 0.2f;
    entry("wood", wood.data, 0.8f, 7);
    entry("binsGrey", binsGrey.data, 0.6f, 33, true);
    if (auto* e = entry("binsBlue", binsBlue.data, 0.6f, 33)) e->albedo = {0.25f, 0.4f, 1.6f};
    if (auto* e = entry("binsYellow", binsYellow.data, 0.6f, 33)) e->albedo = {1.8f, 1.5f, 0.2f};
    if (auto* e = entry("binsBrown", binsBrown.data, 0.6f, 33)) e->albedo = {0.9f, 0.55f, 0.3f};
    // library slots
    using SL = pg::StreetSlot;
    auto slotEntry = [&](const char* name, SL s, float rough, std::uint32_t mat, bool shadow = true) {
        return entry(std::string("street_") + name, street.slot(s), rough, mat, shadow);
    };
    if (auto* e = slotEntry("paint", SL::Paint, 0.32f, 34)) e->metallic = 0.15f;
    if (auto* e = slotEntry("glass", SL::Glass, 0.04f, 9, false)) {
        e->metallic = 0.7f;
        e->albedo = {0.55f, 0.58f, 0.62f};
    }
    slotEntry("rubber", SL::Rubber, 0.75f, 33);
    if (auto* e = slotEntry("chrome", SL::Chrome, 0.2f, 34)) e->metallic = 0.9f;
    if (auto* e = slotEntry("metal", SL::Metal, 0.4f, 34)) e->metallic = 0.4f;
    slotEntry("wood", SL::Wood, 0.85f, 7);
    slotEntry("roofing", SL::Roofing, 0.9f, 6);
    if (auto* e = slotEntry("foliage", SL::Foliage, 0.9f, 31)) e->subsurface = 0.3f;
    scene::MeshEntry* lampE = slotEntry("lampGlass", SL::LampGlow, 0.2f, 35, false);
    scene::MeshEntry* laubeE = slotEntry("shedWindows", SL::WindowGlow, 0.1f, 9, false);
    scene::MeshEntry* headE = slotEntry("headlights", SL::HeadLight, 0.1f, 35, false);
    scene::MeshEntry* tailE = slotEntry("taillights", SL::TailLight, 0.2f, 35, false);
    scene::MeshEntry* hazardE = slotEntry("hazard", SL::Signal, 0.2f, 35, false);
    scene::MeshEntry* blueE = slotEntry("policeLights", SL::Beacon, 0.2f, 35, false);
    if (laubeE) laubeE->albedo = {0.6f, 0.55f, 0.45f};
    {
        int si = 0;
        for (auto& kv : signMeshes)
            if (auto* e = entry("sign" + std::to_string(si++), kv.second.data, 0.45f, 34, false)) e->albedoTexture = kv.first;
    }
    std::fprintf(stderr, "milmesgrund: props (%zu library verts, %zu light hints) %.0f ms\n", street.vertexCount(),
                 street.lights.size(), ms());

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
    std::vector<std::unique_ptr<ZombieRig>> zombieRigs;
    // one skinned mesh per (variant, step phase, walking/shuffling): zombies of a group share it
    struct ZGroup {
        int variant;
        float phase;  // offset in gait cycles
        float stride; // 1 walking, 0.15 shuffling on the spot
        std::unique_ptr<fuhgl::render::Mesh> mesh;
        MD skinned;
        float lastT = -1.f;
    };
    std::vector<ZGroup> zGroups;
    struct Walker { scene::Node* node; float x0, z0, yaw, speed; };
    std::vector<Walker> walkers;
    auto groundY = [&](float x, float z) {
        const float u = std::fabs(x - streetX(z));
        return u < 3.1f ? streetY(z) : u < 5.4f ? streetY(z) + 0.14f : L.height(x, z);
    };
    auto animateZombies = [&](float t) {
        for (ZGroup& g : zGroups) {
            if (g.lastT == t) continue;
            g.lastT = t;
            const ZombieRig& z = *zombieRigs[static_cast<std::size_t>(g.variant)];
            const float tt = t + g.phase / std::max(0.05f, z.gait.cycleHz);
            const std::vector<Mat4> pal = pg::rigPalette(z.rig, pg::solveRigPose(z.rig, zombiePose(z, tt, g.stride)));
            fuhglgraphics::anim::skinMeshCpu(z.bind, z.skin, pal, g.skinned);
            g.mesh->setMeshData(g.skinned);
        }
        for (Walker& w : walkers) { // they shuffle on (a few meters at most, then the shot is over)
            const float d = std::min(w.speed * t, 8.f);
            const float x = w.x0 + std::sin(w.yaw) * d, z = w.z0 + std::cos(w.yaw) * d;
            w.node->translation = {x, groundY(x, z) - 0.03f, z};
        }
    };
    int zombieCount = 0;
    if (args.zombies > 0) {
        const int variants = std::min(args.zombies, 14);
        for (int v = 0; v < variants; ++v) {
            const int res = static_cast<int>((v < 5 ? 200.f : 120.f) * args.res);
            zombieRigs.push_back(makeZombie(1200u + 41u * v, v % 3 == 1 ? pg::Sex::Female : pg::Sex::Male, 19.f + 5.f * v,
                                            std::max(res, 40), v % 3 == 0 || v == 4));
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
            const float s = 0.93f + 0.12f * uni(rng);
            const int variant = z.variant % static_cast<int>(zombieRigs.size());
            // the ones facing the camera walk, the others (at the cars, in the gardens) shuffle
            const float stride = z.face ? 1.f : 0.15f;
            const float phase = static_cast<float>(i % 3) / 3.f;
            std::size_t gi = 0;
            while (gi < zGroups.size() && !(zGroups[gi].variant == variant && zGroups[gi].phase == phase && zGroups[gi].stride == stride)) ++gi;
            if (gi == zGroups.size()) zGroups.push_back({variant, phase, stride, std::make_unique<fuhgl::render::Mesh>(), MD{}});
            scene::Node& n = world.createChild("zombie" + std::to_string(i));
            n.translation = {x, groundY(x, z.v) - 0.03f, z.v};
            n.scale = {s, s, s};
            n.rotation = fm::fromAxisAngle(yaw, {0.f, 1.f, 0.f});
            scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(zGroups[gi].mesh.get());
            e.roughness = 0.55f;
            e.subsurface = 0.15f;
            e.materialId = 20;
            if (z.face) {
                const pg::Gait& g = zombieRigs[static_cast<std::size_t>(variant)]->gait;
                walkers.push_back({&n, x, z.v, yaw, g.strideLength * g.cycleHz * s});
            }
        }
        const double ta = ms();
        animateZombies(0.f);
        std::size_t verts = 0;
        for (const ZGroup& g : zGroups) verts += g.skinned.vertices.size() / 11;
        std::fprintf(stderr, "milmesgrund: %zu skinned zombie groups (%zu verts, %.0f ms per pose), %zu walking\n", zGroups.size(),
                     verts, ms() - ta, walkers.size());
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
            animateZombies(animT);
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

    if (args.walk > 0) {
        // the horde shuffling up the street: 12 frames per second, each frame converged on its own
        // (TAA history reset), so the skinned meshes do not smear
        wcomp.system.setTimeOfDay(sunrise + 1.2f);
        setWeather(weather::WeatherType::PartlyCloudy, 0.2f, 0.004f);
        aim({1.4f, streetY(12.f) + 1.7f, 12.f}, {-0.2f, streetY(-40.f) + 1.4f, -40.f});
        for (int i = 0; i < 90; ++i) {
            rainComp.system.setEmitter(weather::rainVolumeConfig(weather::presetFor(weather::WeatherType::Clear), cam.position, 16.f));
            rainComp.system.update(1.f / 30.f);
        }
        for (int f = 0; f < args.walk; ++f) {
            renderer.resetTemporalHistory();
            renderFrames(1, 1.f / 12.f, false);
            renderFrames(std::max(1, args.frames - 1), 0.f, false);
            char path[512];
            std::snprintf(path, sizeof(path), "%s_walk_%03d.png", args.prefix.c_str(), f);
            if (!save(path)) return 1;
            std::fprintf(stderr, "milmesgrund: %s (t %.2f s)\n", path, animT);
        }
        return 0;
    }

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
        if (!args.only.empty() && ("," + args.only + ",").find("," + std::string(name) + ",") == std::string::npos) continue;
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
