// G43-G45 showcase: a dark, wet cave lit only by a campfire. A zombie stands right behind
// the fire, seen through the shimmering heat haze above the flames; a second one lurks in
// the dark tunnel, only its silhouette caught by a cold draft of moonlight. In the
// foreground an oil lantern (G45 glass cylinder + a tiny candle fire), a green bottle and
// a crystal ball that shows the fire upside down (solid-glass refraction with
// dispersion). Bones and a skull lie around the fire, a puddle mirrors it (G13 water with
// point-light glitter).
//
// Exercises: G44 volumetric blackbody fire + heat haze + flickering blackbody fire light,
// G44 blackbody-cooled embers (streaks), G45 glass, G13/G43 water, G32 procedural zombies,
// G25/G29 SDF cave, CSM + point shadows, HBAO, SSR, volumetric fog, bloom and a G40 custom
// post pass (vignette + film grain + cold desaturation of the shadows).
// Headless (surfaceless EGL) -> PNG for docs/images/.
//
// Usage: fuhglgraphics_zombie_cave_screenshot --prefix g44_zombie_cave [--shot 0|1|2]
//          [--width 1280] [--height 720] [--frames 24] [--scale 1.0] [--res 1.0]
//          [--no-fire] [--no-haze] [--no-glass] [--haze 1.0]
//   shot 0: wide (fire + zombie), 1: close-up through the heat haze, 2: the glass props
// Exit code 2 when no headless GL context is available.

#include <fuhglgraphics/graphics.hpp>

#include <fuhglgraphics/procedural/creaturegen.hpp>
#include <fuhglgraphics/procedural/hairgen.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>
#include <fuhglgraphics/procedural/sdf.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/math/noise.hpp>
#include <fuhgl/render.hpp>
#include <fuhgl/skybox.hpp>

#include "../screenshot/png_writer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {

using fuhgl::math::Vec3;
namespace pg = fuhglgraphics::procedural;
namespace sdf = fuhglgraphics::procedural::sdf;

struct Args {
    std::string prefix = "g44_zombie_cave";
    int shot = 0;
    int width = 1280, height = 720, frames = 24;
    float scale = 1.f, res = 1.f, haze = 1.f;
    bool fire = true, hazeOn = true, glass = true;
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--prefix") == 0 && i + 1 < argc) a.prefix = argv[++i];
        else if (std::strcmp(argv[i], "--shot") == 0 && i + 1 < argc) a.shot = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--width") == 0 && i + 1 < argc) a.width = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--height") == 0 && i + 1 < argc) a.height = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) a.frames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--scale") == 0 && i + 1 < argc) a.scale = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--res") == 0 && i + 1 < argc) a.res = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--haze") == 0 && i + 1 < argc) a.haze = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--no-fire") == 0) a.fire = false;
        else if (std::strcmp(argv[i], "--no-haze") == 0) a.hazeOn = false;
        else if (std::strcmp(argv[i], "--no-glass") == 0) a.glass = false;
    }
    return a;
}

// --- layout ---------------------------------------------------------------------------
constexpr Vec3 kFire{0.f, 0.06f, 1.0f};       // fire base (on the log pile)
constexpr Vec3 kZombie{0.62f, 0.f, -0.7f};    // lead zombie, right behind the fire
constexpr Vec3 kLurker{-1.45f, 0.f, -7.4f};    // second zombie deep in the tunnel
constexpr Vec3 kLantern{-0.78f, 0.34f, 2.45f}; // lantern on a rock ledge (left foreground)
constexpr Vec3 kBall{-0.05f, 0.42f, 2.75f};     // crystal ball on a stand, just below the line of sight to the fire
constexpr Vec3 kBottle{-0.52f, 0.33f, 2.38f};  // on the ledge next to the lantern

float ellipsoid(const Vec3& p, const Vec3& r) { // cheap ellipsoid distance bound
    const Vec3 q{p.x / r.x, p.y / r.y, p.z / r.z};
    return (std::sqrt(fuhgl::math::dot(q, q)) - 1.f) * std::min(r.x, std::min(r.y, r.z));
}

float capsule(const Vec3& p, const Vec3& a, const Vec3& b, float r) {
    const Vec3 pa = p - a, ba = b - a;
    const float h = std::clamp(fuhgl::math::dot(pa, ba) / fuhgl::math::dot(ba, ba), 0.f, 1.f);
    const Vec3 d = pa - ba * h;
    return std::sqrt(fuhgl::math::dot(d, d)) - r;
}

// cave SDF (negative inside the rock): rough chamber + a long tunnel into the dark, flat-ish
// floor with bumps, everything displaced by fbm for broken, wet rock
float caveField(const Vec3& p) {
    const float chamber = ellipsoid(p - Vec3{0.f, 1.3f, 0.6f}, {3.4f, 2.6f, 4.3f});
    const float tunnel = capsule(p, {0.f, 1.25f, -1.5f}, {-1.6f, 1.35f, -12.f}, 1.55f);
    const float side = ellipsoid(p - Vec3{2.6f, 1.0f, -2.2f}, {1.4f, 1.3f, 1.6f});
    float hollow = sdf::smoothMin(chamber, tunnel, 1.2f);
    hollow = sdf::smoothMin(hollow, side, 0.8f);
    const float bump = 0.06f * fuhgl::math::fbm3(p.x * 1.3f, 0.f, p.z * 1.3f, 3, 5u);
    const float floorCut = -(p.y - bump); // rock below the floor
    hollow = std::max(hollow, floorCut);
    const float n = fuhgl::math::fbm3(p.x * 0.9f + 1.7f, p.y * 1.1f, p.z * 0.9f - 3.3f, 4, 17u);
    const float rock = sdf::box(p - Vec3{0.f, 2.f, -3.f}, {7.f, 4.f, 11.f});
    return std::max(rock, -(hollow + (n - 0.5f) * 0.55f));
}

// human skull (cranium + face + jaw, eye sockets + nose hole carved), ~0.2 m
float skullField(const Vec3& p) {
    float d = ellipsoid(p - Vec3{0.f, 0.11f, -0.01f}, {0.075f, 0.085f, 0.095f});
    d = sdf::smoothMin(d, ellipsoid(p - Vec3{0.f, 0.06f, 0.055f}, {0.06f, 0.06f, 0.05f}), 0.03f);
    d = sdf::smoothMin(d, sdf::roundedBox(p - Vec3{0.f, 0.02f, 0.06f}, {0.042f, 0.018f, 0.035f}, 0.012f), 0.02f);
    for (int s = -1; s <= 1; s += 2) // eye sockets
        d = std::max(d, -sdf::sphere(p - Vec3{0.028f * s, 0.085f, 0.098f}, 0.022f));
    d = std::max(d, -ellipsoid(p - Vec3{0.f, 0.058f, 0.105f}, {0.01f, 0.016f, 0.02f})); // nose
    return d;
}

// long bone with knobbly ends, along x, ~0.4 m
float boneField(const Vec3& p) {
    float d = capsule(p, {-0.17f, 0.f, 0.f}, {0.17f, 0.f, 0.f}, 0.018f);
    for (int s = -1; s <= 1; s += 2) {
        d = sdf::smoothMin(d, sdf::sphere(p - Vec3{0.19f * s, 0.f, 0.017f}, 0.028f), 0.02f);
        d = sdf::smoothMin(d, sdf::sphere(p - Vec3{0.19f * s, 0.f, -0.017f}, 0.026f), 0.02f);
    }
    return d;
}

// bottle: body cylinder + shoulder + neck (outer surface of a thin glass shell)
float bottleField(const Vec3& p) {
    const float body = sdf::cylinder(p, 0.055f, 0.19f) - 0.006f;
    const float shoulder = sdf::sphere(p - Vec3{0.f, 0.19f, 0.f}, 0.058f);
    const float neck = sdf::cylinder(p - Vec3{0.f, 0.2f, 0.f}, 0.017f, 0.11f);
    return sdf::smoothMin(sdf::smoothMin(body, shoulder, 0.03f), neck, 0.03f);
}

fuhgl::render::MeshData colorize(fuhgl::render::MeshData md, float scale, unsigned seed, const Vec3& base,
                                 const Vec3& dark) {
    for (std::size_t i = 0; i + 10 < md.vertices.size(); i += 11) {
        const float x = md.vertices[i], y = md.vertices[i + 1], z = md.vertices[i + 2];
        const float n = fuhgl::math::fbm3(x * scale, y * scale, z * scale, 4, seed);
        const Vec3 c = fuhgl::math::lerp(dark, base, std::clamp(n * 1.4f - 0.2f, 0.f, 1.f));
        md.vertices[i + 6] = c.x;
        md.vertices[i + 7] = c.y;
        md.vertices[i + 8] = c.z;
    }
    return md;
}

// smooth surface of revolution around +y from a (radius, y) profile (bottom -> top) with
// analytic normals — glass needs smooth normals, marching-cubes facets would show up as a
// staircase in the refraction
fuhgl::render::MeshData latheMesh(const std::vector<fuhgl::math::Vec2>& prof, int segs) {
    fuhgl::render::MeshData md;
    const int n = static_cast<int>(prof.size());
    for (int i = 0; i < n; ++i) {
        const fuhgl::math::Vec2 a = prof[static_cast<std::size_t>(std::max(i - 1, 0))];
        const fuhgl::math::Vec2 b = prof[static_cast<std::size_t>(std::min(i + 1, n - 1))];
        float nr = b.y - a.y, ny = -(b.x - a.x);
        const float l = std::sqrt(nr * nr + ny * ny);
        nr /= std::max(l, 1e-6f);
        ny /= std::max(l, 1e-6f);
        for (int j = 0; j <= segs; ++j) {
            const float th = 2.f * fuhgl::math::kPi * static_cast<float>(j) / static_cast<float>(segs);
            const float c = std::cos(th), s = std::sin(th);
            const float r = prof[static_cast<std::size_t>(i)].x, y = prof[static_cast<std::size_t>(i)].y;
            md.vertices.insert(md.vertices.end(), {r * c, y, r * s, nr * c, ny, nr * s, 1.f, 1.f, 1.f,
                                                   static_cast<float>(j) / segs, static_cast<float>(i) / (n - 1)});
        }
    }
    for (int i = 0; i + 1 < n; ++i)
        for (int j = 0; j < segs; ++j) {
            const unsigned a = static_cast<unsigned>(i * (segs + 1) + j), b = a + 1;
            const unsigned c = a + static_cast<unsigned>(segs + 1), d = c + 1;
            md.indices.insert(md.indices.end(), {a, c, b, b, c, d});
        }
    return md;
}

// a G32 zombie: human blueprint -> zombify -> optional reaching / walking pose -> mesh
fuhgl::render::MeshData zombieMesh(unsigned seed, pg::Sex sex, float age, int res, bool reach, float walkT,
                                   float* heightOut) {
    pg::HumanTraits t;
    t.sex = sex;
    t.ageYears = age;
    t.skinTone = 0.35f;
    t.hairTone = 0.15f;
    t.bodyFat = 0.2f;
    pg::HumanBlueprint bp = pg::deriveHumanBlueprint(t, seed);
    bp.strandHair = true;
    pg::Skeleton skel = pg::buildHumanSkeleton(bp);
    pg::Anatomy an = pg::deriveHumanAnatomy(bp);
    pg::HumanLook look = pg::deriveHumanLook(t, seed);
    pg::Gait gait = pg::deriveHumanGait(bp);
    pg::ZombieParams zp;
    zp.seed = seed;
    zp.decay = 0.95f;
    pg::zombifySkeleton(skel, zp);
    an = pg::zombifyAnatomy(an, skel, zp);
    look = pg::zombifyLook(look, zp);
    gait = pg::zombifyGait(gait, zp);
    std::vector<Vec3> pose;
    if (walkT >= 0.f) pose = pg::creatureGaitPose(skel, gait, walkT, {});
    else
        for (int i = 0; i < static_cast<int>(skel.nodes.size()); ++i) pose.push_back(skel.worldPos(i));
    if (reach) {
        // arms stretched toward the fire (+z), slightly asymmetric, hands hanging limp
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
            const float lu = fuhgl::math::length(pose[e] - pose[s]);
            const float lf = fuhgl::math::length(pose[w] - pose[e]);
            const float lh = fuhgl::math::length(pose[h] - pose[w]);
            const Vec3 up = fuhgl::math::normalize(Vec3{sx * 0.12f, sd == 0 ? -0.05f : 0.12f, 1.f});
            const Vec3 fo = fuhgl::math::normalize(Vec3{-sx * 0.08f, sd == 0 ? -0.18f : 0.02f, 1.f});
            pose[e] = pose[s] + up * lu;
            pose[w] = pose[e] + fo * lf;
            pose[h] = pose[w] + fuhgl::math::normalize(Vec3{0.f, -1.f, 0.6f}) * lh;
        }
    }
    skel = pg::applyPose(skel, pose);
    pg::SurfaceMasks surf = pg::extractSurface(skel, an, res, {1.f, 1.f, 1.f});
    pg::paintHuman(surf, skel, bp, look, an);
    pg::appendMesh(surf.mesh, pg::generateHair(skel, bp, look, an, {}, seed));
    if (heightOut) *heightOut = surf.bmax.y;
    std::fprintf(stderr, "zombie_cave: zombie seed %u -> %zu tris\n", seed, surf.mesh.indices.size() / 3);
    return surf.mesh;
}

// near-black cave "sky" with a faint cold glow where the tunnel opens (-z)
fuhgl::Texture makeCaveSky(int size) {
    fuhgl::Texture cube;
    if (!cube.create(fuhgl::Texture::Target::Cube)) return cube;
    cube.bind();
    const fuhgl::Texture::CubeFace order[6] = {
        fuhgl::Texture::CubeFace::PosX, fuhgl::Texture::CubeFace::NegX, fuhgl::Texture::CubeFace::PosY,
        fuhgl::Texture::CubeFace::NegY, fuhgl::Texture::CubeFace::PosZ, fuhgl::Texture::CubeFace::NegZ,
    };
    const Vec3 glowDir = fuhgl::math::normalize(Vec3{-0.15f, 0.1f, -1.f});
    std::vector<unsigned char> px(static_cast<std::size_t>(size) * size * 4);
    for (int face = 0; face < 6; ++face) {
        for (int j = 0; j < size; ++j) {
            for (int i = 0; i < size; ++i) {
                const float u = 2.f * (i + 0.5f) / size - 1.f;
                const float v = 2.f * (j + 0.5f) / size - 1.f;
                Vec3 dir;
                switch (face) {
                    case 0: dir = {1.f, -v, -u}; break;
                    case 1: dir = {-1.f, -v, u}; break;
                    case 2: dir = {u, 1.f, v}; break;
                    case 3: dir = {u, -1.f, -v}; break;
                    case 4: dir = {u, -v, 1.f}; break;
                    default: dir = {-u, -v, -1.f}; break;
                }
                dir = fuhgl::math::normalize(dir);
                Vec3 col{0.010f, 0.012f, 0.018f};
                col += Vec3{0.10f, 0.16f, 0.30f} * std::pow(std::max(fuhgl::math::dot(dir, glowDir), 0.f), 24.f);
                unsigned char* p = px.data() + (static_cast<std::size_t>(j) * size + i) * 4;
                p[0] = static_cast<unsigned char>(std::min(255.f, col.x * 255.f));
                p[1] = static_cast<unsigned char>(std::min(255.f, col.y * 255.f));
                p[2] = static_cast<unsigned char>(std::min(255.f, col.z * 255.f));
                p[3] = 255;
            }
        }
        cube.setImageCubeFace(order[face], 0, fuhgl::gl::GL_RGBA8, size, fuhgl::gl::GL_RGBA,
                              fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    }
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_R, fuhgl::gl::GL_CLAMP_TO_EDGE);
    return cube;
}

// G40 custom post pass: horror grade — cold, desaturated shadows, warm highlights, strong
// vignette, film grain (runs on the tonemapped LDR image)
constexpr const char* kGradeFrag = R"GLSL(#version 330 core
in vec2 vUV;
uniform sampler2D uSrc;
uniform float uTime;
uniform float uAspect;
out vec4 FragColor;
float hash(vec2 p) { p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }
void main() {
    vec3 c = texture(uSrc, vUV).rgb;
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    // split toning: shadows pulled to a sickly cold teal, highlights stay fire-warm
    vec3 cold = mix(vec3(l), c, 0.55) * vec3(0.86, 0.98, 1.08);
    c = mix(cold, c, smoothstep(0.03, 0.3, l));
    // vignette (elliptic, heavy)
    vec2 q = (vUV - 0.5) * vec2(uAspect, 1.0);
    float vig = smoothstep(1.05, 0.25, length(q) * 1.25);
    c *= mix(0.18, 1.0, vig);
    // film grain, stronger in the dark
    float g = hash(vUV * vec2(1931.0, 1213.0) + uTime) - 0.5;
    c += g * mix(0.05, 0.015, l);
    FragColor = vec4(max(c, 0.0), 1.0);
}
)GLSL";

constexpr const char* kFsVert = R"GLSL(#version 330 core
out vec2 vUV;
void main() {
    vec2 pos = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)) * 2.0 - 1.0;
    vUV = pos * 0.5 + 0.5;
    gl_Position = vec4(pos, 0.0, 1.0);
}
)GLSL";

bool compileFs(fuhgl::render::Material& mat, const char* frag) {
    if (!mat.create()) return false;
    fuhgl::Shader vs(fuhgl::Shader::Type::Vertex), fs(fuhgl::Shader::Type::Fragment);
    if (!vs.compile(kFsVert) || !fs.compile(frag)) {
        std::fprintf(stderr, "zombie_cave: grade shader: %s %s\n", vs.infoLog().c_str(), fs.infoLog().c_str());
        return false;
    }
    mat.program().attach(vs);
    mat.program().attach(fs);
    return mat.program().link();
}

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
    if (!window.create("fuhglgraphics_zombie_cave_screenshot", 64, 64)) {
        std::fprintf(stderr, "zombie_cave: no GL context (headless without EGL?)\n");
        return 2;
    }
    if (!fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "zombie_cave: context below GL 3.3\n");
        return 2;
    }

    // --- geometry ---------------------------------------------------------------------
    const int caveRes = static_cast<int>(150 * args.res);
    fuhgl::render::MeshData caveData = pg::meshFromSdf(caveField, {-7.f, -0.6f, -14.f}, {7.f, 6.f, 8.f},
                                                       caveRes, {1.f, 1.f, 1.f});
    caveData = colorize(std::move(caveData), 1.6f, 3u, {0.30f, 0.26f, 0.22f}, {0.08f, 0.075f, 0.07f});
    fuhgl::render::Mesh caveMesh;
    caveMesh.setMeshData(caveData);
    std::fprintf(stderr, "zombie_cave: cave %zu tris\n", caveData.indices.size() / 3);

    fuhgl::render::Mesh skullMesh, boneMesh, stoneMesh, logMesh, stalMesh, bottleMesh, lanternGlass,
        lanternCap, ballMesh, ballStand;
    skullMesh.setMeshData(colorize(pg::meshFromSdf(skullField, {-0.12f, -0.02f, -0.14f}, {0.12f, 0.24f, 0.16f}, 64),
                                   18.f, 7u, {0.78f, 0.72f, 0.58f}, {0.36f, 0.30f, 0.22f}));
    boneMesh.setMeshData(colorize(pg::meshFromSdf(boneField, {-0.25f, -0.06f, -0.06f}, {0.25f, 0.06f, 0.06f}, 64),
                                  14.f, 9u, {0.76f, 0.70f, 0.56f}, {0.40f, 0.33f, 0.24f}));
    stoneMesh.setMeshData(colorize(pg::meshFromSdf(
                                       [](const Vec3& p) {
                                           return ellipsoid(p, {0.16f, 0.1f, 0.13f}) +
                                                  0.03f * fuhgl::math::fbm3(p.x * 9.f, p.y * 9.f, p.z * 9.f, 3, 4u);
                                       },
                                       {-0.22f, -0.15f, -0.2f}, {0.22f, 0.15f, 0.2f}, 32),
                                   6.f, 4u, {0.34f, 0.31f, 0.28f}, {0.12f, 0.11f, 0.10f}));
    logMesh = fuhgl::render::makeCylinder(0.07f, 0.75f)->buildMesh(24, {0.16f, 0.10f, 0.06f},
                                                                    fuhgl::render::SolidUv::Cylindrical);
    stalMesh = fuhgl::render::makeCone(0.16f, 1.f)->buildMesh(20, {0.22f, 0.2f, 0.18f}, fuhgl::render::SolidUv::Cylindrical);
    { // glass bodies as smooth lathes: wine bottle, bulged lantern chimney, crystal ball
        std::vector<fuhgl::math::Vec2> bottle = {{0.f, 0.f}, {0.045f, 0.002f}, {0.056f, 0.012f}, {0.058f, 0.05f},
                                                 {0.058f, 0.17f}, {0.054f, 0.2f}, {0.04f, 0.235f}, {0.022f, 0.26f},
                                                 {0.017f, 0.29f}, {0.017f, 0.32f}, {0.02f, 0.325f}, {0.018f, 0.333f}};
        bottleMesh.setMeshData(latheMesh(bottle, 48));
        std::vector<fuhgl::math::Vec2> chimney;
        for (int i = 0; i <= 16; ++i) {
            const float t = static_cast<float>(i) / 16.f;
            chimney.push_back({0.052f + 0.03f * std::sin(t * fuhgl::math::kPi), -0.1f + 0.2f * t});
        }
        lanternGlass.setMeshData(latheMesh(chimney, 48));
        std::vector<fuhgl::math::Vec2> ball;
        for (int i = 0; i <= 32; ++i) {
            const float a = -0.5f * fuhgl::math::kPi + fuhgl::math::kPi * static_cast<float>(i) / 32.f;
            ball.push_back({0.13f * std::cos(a), 0.13f * std::sin(a)});
        }
        ballMesh.setMeshData(latheMesh(ball, 64));
    }
    { // lantern caps (sooty iron discs) + a turned wooden pedestal for the crystal ball
        fuhgl::render::MeshData cap = latheMesh({{0.f, -0.018f}, {0.085f, -0.018f}, {0.092f, -0.008f}, {0.092f, 0.008f},
                                                 {0.07f, 0.018f}, {0.02f, 0.03f}, {0.f, 0.032f}}, 40);
        for (std::size_t i = 6; i + 4 < cap.vertices.size(); i += 11) {
            cap.vertices[i] = 0.12f;
            cap.vertices[i + 1] = 0.10f;
            cap.vertices[i + 2] = 0.085f;
        }
        lanternCap.setMeshData(cap);
        fuhgl::render::MeshData stand = latheMesh({{0.f, -0.09f}, {0.08f, -0.09f}, {0.08f, -0.07f}, {0.045f, -0.05f},
                                                   {0.03f, 0.f}, {0.045f, 0.05f}, {0.07f, 0.075f}, {0.075f, 0.09f},
                                                   {0.f, 0.09f}}, 40);
        for (std::size_t i = 6; i + 4 < stand.vertices.size(); i += 11) {
            stand.vertices[i] = 0.22f;
            stand.vertices[i + 1] = 0.13f;
            stand.vertices[i + 2] = 0.07f;
        }
        ballStand.setMeshData(stand);
    }

    const int zRes = static_cast<int>(190 * args.res);
    float zH = 1.7f, lH = 1.7f;
    fuhgl::render::Mesh zombie, lurker;
    zombie.setMeshData(zombieMesh(41u, pg::Sex::Male, 46.f, zRes, false, -1.f, &zH)); // zombify raises the arms
    lurker.setMeshData(zombieMesh(77u, pg::Sex::Female, 33.f, static_cast<int>(140 * args.res), false, 0.35f, &lH));

    // --- scene --------------------------------------------------------------------------
    scene::Scene scene;
    auto& fx = scene.root().effects;
    for (render::Effect e : {render::Effect::Taa, render::Effect::Upscale, render::Effect::Tonemap,
                             render::Effect::Ibl, render::Effect::CsmShadows, render::Effect::PointShadows,
                             render::Effect::Hbao, render::Effect::Ssr, render::Effect::Bloom,
                             render::Effect::VolumetricFog, render::Effect::Particles, render::Effect::Water,
                             render::Effect::Subsurface, render::Effect::Glass, render::Effect::Fire,
                             render::Effect::HeatHaze})
        fx.enable(e);
    fx.params.exposure = 1.1f;
    fx.params.taaBlend = 0.2f;
    fx.params.bloomThreshold = 1.3f;
    fx.params.bloomStrength = 0.55f;
    fx.params.ssrMaxSteps = 48;
    fx.params.ssrStrength = 0.6f;
    fx.params.ssrMaxDist = 8.f;
    fx.params.hbaoRadius = 0.9f;
    fx.params.hbaoPower = 2.0f;
    fx.params.volumetricDensity = 0.012f;
    fx.params.volumetricCloudiness = 0.55f;
    fx.params.volumetricHeightFalloff = 2.5f;
    fx.params.volumetricNoiseScale = 1.6f;
    fx.params.volumetricMaxDist = 14.f;
    fx.params.volumetricStrength = 0.6f;
    fx.params.volumetricAnisotropy = 0.45f;
    fx.params.volumetricSteps = 32;
    fx.params.volumetricPointLights = 1.f; // the fire glows in the cave air
    fx.params.sssScale = 0.8f;
    fx.params.shadowCenter = {0.f, 1.f, -1.f};
    fx.params.shadowRadius = 9.f;

    auto addMesh = [&](const std::string& name, fuhgl::render::Mesh* mesh, const Vec3& pos, const Vec3& scale,
                       float yaw, float rough, std::uint32_t mat, bool shadow = true) -> scene::MeshEntry& {
        scene::Node& n = scene.root().createChild(name);
        n.translation = pos;
        n.scale = scale;
        n.rotation = fuhgl::math::fromAxisAngle(yaw, {0.f, 1.f, 0.f});
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(mesh);
        e.roughness = rough;
        e.castShadow = shadow;
        e.materialId = mat;
        return e;
    };
    addMesh("cave", &caveMesh, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}, 0.f, 0.55f, 1, false); // wet rock: glossy

    // campfire: crossed logs, glowing at the core, a ring of stones
    for (int i = 0; i < 4; ++i) {
        scene::Node& n = scene.root().createChild("log" + std::to_string(i));
        n.translation = {kFire.x, 0.07f + 0.03f * (i % 2), kFire.z};
        n.rotation = fuhgl::math::fromAxisAngle(0.4f + i * 0.8f, {0.f, 1.f, 0.f}) *
                     fuhgl::math::fromAxisAngle(1.45f, {1.f, 0.f, 0.f});
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(&logMesh);
        e.roughness = 0.95f;
        e.emissive = Vec3{0.45f, 0.09f, 0.012f} * (0.6f + 0.4f * (i % 2)); // glowing charcoal
        e.materialId = 10;
    }
    for (int i = 0; i < 11; ++i) {
        const float a = i * 2.f * fuhgl::math::kPi / 11.f;
        addMesh("ring" + std::to_string(i), &stoneMesh, {kFire.x + std::cos(a) * 0.52f, 0.05f, kFire.z + std::sin(a) * 0.48f},
                {1.f, 0.9f + 0.3f * std::sin(a * 3.f), 1.f}, a, 0.7f, 11);
    }
    // bones + skulls around the fire
    addMesh("skull0", &skullMesh, {-0.8f, 0.0f, 1.55f}, {1.1f, 1.1f, 1.1f}, 0.5f, 0.6f, 12).subsurface = 0.2f;
    {
        scene::Node& n = scene.root().createChild("skull1");
        n.translation = {0.95f, 0.02f, 0.35f};
        n.rotation = fuhgl::math::fromAxisAngle(-0.9f, {0.f, 1.f, 0.f}) * fuhgl::math::fromAxisAngle(1.2f, {0.f, 0.f, 1.f});
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(&skullMesh);
        e.roughness = 0.6f;
        e.materialId = 12;
    }
    const float boneData[][4] = {{-0.6f, 1.95f, 0.3f, 1.f}, {0.7f, 1.8f, 2.1f, 0.9f}, {-1.3f, 0.6f, 1.2f, 1.1f},
                                 {1.4f, -0.4f, -0.6f, 1.f}, {-0.2f, -1.3f, 2.6f, 0.8f}};
    for (int i = 0; i < 5; ++i)
        addMesh("bone" + std::to_string(i), &boneMesh, {boneData[i][0], 0.03f, boneData[i][1]},
                {boneData[i][3], boneData[i][3], boneData[i][3]}, boneData[i][2], 0.55f, 12);
    // stalactites
    std::mt19937 rng(5u);
    std::uniform_real_distribution<float> uni(0.f, 1.f);
    for (int i = 0; i < 14; ++i) {
        const float x = (uni(rng) - 0.5f) * 5.f, z = -3.5f + uni(rng) * 6.f;
        // ceiling height by stepping up through the SDF
        float y = 1.5f;
        while (y < 5.5f && caveField({x, y, z}) < 0.f) y += 0.05f;
        if (y >= 5.5f || y < 2.2f) continue;
        scene::Node& n = scene.root().createChild("stal" + std::to_string(i));
        const float len = 0.4f + 0.9f * uni(rng);
        n.translation = {x, y - len * 0.5f + 0.1f, z};
        n.scale = {0.6f + 0.6f * uni(rng), len, 0.6f + 0.6f * uni(rng)};
        n.rotation = fuhgl::math::fromAxisAngle(fuhgl::math::kPi, {1.f, 0.f, 0.f});
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(&stalMesh);
        e.roughness = 0.35f; // dripping wet
        e.materialId = 2;
    }

    // the zombies
    {
        scene::MeshEntry& e = addMesh("zombie", &zombie, kZombie, {1.f, 1.f, 1.f}, -0.25f, 0.6f, 20); // faces the camera
        e.subsurface = 0.15f; // waxy, translucent dead skin in the firelight
    }
    addMesh("lurker", &lurker, kLurker, {1.f, 1.f, 1.f}, 0.25f, 0.6f, 21).subsurface = 0.4f;

    // props for the glass: rock ledge + lantern caps, ball stand
    addMesh("ledge", &stoneMesh, {-0.66f, 0.13f, 2.42f}, {2.4f, 2.0f, 1.8f}, 0.25f, 0.7f, 11);
    addMesh("capTop", &lanternCap, {kLantern.x, kLantern.y + 0.215f, kLantern.z}, {0.85f, 1.f, 0.85f}, 0.f, 0.5f, 30)
        .metallic = 0.6f;
    addMesh("capBot", &lanternCap, {kLantern.x, kLantern.y - 0.005f, kLantern.z}, {0.85f, 1.f, 0.85f}, 0.f, 0.5f, 30)
        .metallic = 0.6f;
    addMesh("ballStand", &ballStand, {kBall.x, kBall.y - 0.21f, kBall.z}, {1.f, 1.f, 1.f}, 0.f, 0.45f, 31);

    // --- G45 glass ---
    if (args.glass) {
        auto addGlass = [&](const std::string& name, const fuhgl::render::Mesh* mesh, const Vec3& pos,
                            const render::GlassMaterial& m, const fuhgl::math::Quat& rot = {}) {
            scene::Node& n = scene.root().createChild(name);
            n.translation = pos;
            n.rotation = rot;
            auto& g = n.attach<scene::GlassComponent>();
            g.mesh = mesh;
            g.material = m;
        };
        render::GlassMaterial lantern = render::windowGlass();
        lantern.transmittanceColor = {0.93f, 0.86f, 0.66f}; // old, smoky amber glass
        lantern.transmittanceDistance = 0.008f;
        lantern.roughness = 0.12f; // sooty, slightly hazy old glass
        addGlass("lanternGlass", &lanternGlass, {kLantern.x, kLantern.y + 0.1f, kLantern.z}, lantern);
        addGlass("bottle", &bottleMesh, kBottle, render::bottleGlass({0.25f, 0.55f, 0.22f}));
        render::GlassMaterial ball = render::crystalGlass();
        ball.thickness = 0.26f;
        addGlass("crystalBall", &ballMesh, kBall, ball);
    }

    // --- G44 fire ---
    std::vector<particles::ParticleSystem*> systems;
    {
        scene::Node& n = scene.root().createChild("campfire");
        n.translation = kFire;
        auto& fc = n.attach<scene::FireComponent>();
        fc.fire.radius = 0.3f;
        fc.fire.height = 1.25f;
        fc.fire.temperature = 1550.f;
        fc.fire.intensity = 1.f;
        fc.fire.turbulence = 1.1f;
        fc.fire.soot = 0.45f;
        fc.fire.plumeHeight = 2.4f;
        fc.fire.hazeStrength = args.haze;
        fc.fire.eddyScale = 0.07f;
        fc.fire.seed = 3u;
        fc.fire.visible = args.fire;
        fc.lightIntensity = 6.f;
        fc.lightRange = 9.f;
    }
    {
        scene::Node& n = scene.root().createChild("candle");
        n.translation = {kLantern.x, kLantern.y + 0.03f, kLantern.z};
        auto& fc = n.attach<scene::FireComponent>();
        fc.fire.radius = 0.014f;
        fc.fire.height = 0.06f;
        fc.fire.temperature = 1450.f;
        fc.fire.intensity = 1.6f;
        fc.fire.turbulence = 0.4f;
        fc.fire.soot = 0.1f;
        fc.fire.plumeHeight = 0.15f;
        fc.fire.seed = 11u;
        fc.fire.visible = args.fire;
        fc.lightIntensity = 2.5f;
        fc.lightRange = 4.f;
    }
    if (args.fire) {
        { // smoke first (alpha), embers on top (additive, blackbody-cooled streaks)
            scene::Node& n = scene.root().createChild("smoke");
            auto& em = n.attach<scene::ParticleEmitterComponent>();
            em.config.position = {kFire.x, kFire.y + 1.25f, kFire.z};
            em.config.speed = 0.55f;
            em.config.spread = 0.25f;
            em.config.rate = 18.f;
            em.config.lifetime = 3.5f;
            em.config.size = 0.25f;
            em.config.grow = 0.55f;
            em.config.color = {0.006f, 0.0045f, 0.0035f}; // soot: darker than the cave air
            em.config.alpha = 0.16f;
            em.config.gravity = 0.25f;
            em.config.wind = {0.f, 0.f, -0.12f}; // draft toward the tunnel
            em.config.drag = 0.6f;
            em.config.blend = particles::BlendMode::Alpha;
            if (em.system.create(4096, em.config)) systems.push_back(&em.system);
        }
        {
            scene::Node& n = scene.root().createChild("embers");
            auto& em = n.attach<scene::ParticleEmitterComponent>();
            em.config.position = {kFire.x, kFire.y + 0.15f, kFire.z};
            em.config.spawnBox = {0.18f, 0.05f, 0.18f};
            em.config.speed = 1.7f;
            em.config.spread = 0.45f;
            em.config.rate = 26.f;
            em.config.lifetime = 1.6f;
            em.config.size = 0.012f;
            em.config.grow = 0.f;
            em.config.color = {2.5f, 2.5f, 2.5f}; // gain on the blackbody radiance
            em.config.alpha = 1.f;
            em.config.gravity = 0.9f;
            em.config.wind = {0.25f, 0.f, -0.15f};
            em.config.drag = 0.9f;
            em.config.temperature = 1900.f;
            em.config.streak = 0.035f;
            em.config.blend = particles::BlendMode::Additive;
            if (em.system.create(2048, em.config)) systems.push_back(&em.system);
        }
    }

    // puddle in front of the fire (mirrors the flames, wavelets from drips)
    {
        scene::Node& wn = scene.root().createChild("puddle");
        wn.translation = {0.9f, 0.035f, 2.05f};
        auto& wc = wn.attach<scene::WaterComponent>();
        if (wc.surface.create(64, 1.6f)) {
            wc.surface.waves = {{{1.f, 0.3f}, 0.002f, 0.6f, 0.4f, 0.3f, 0.f}, {{-0.5f, 0.9f}, 0.0015f, 0.35f, 0.3f, 0.3f, 1.7f}};
            wc.surface.foamStrength = 0.f;
            wc.surface.reflectionStrength = 1.f;
            wc.surface.deepColor = {0.01f, 0.01f, 0.012f};
            wc.surface.shallowColor = {0.04f, 0.035f, 0.03f};
            wc.surface.sssStrength = 0.f;
            wc.surface.glintPower = 900.f;
            wc.surface.pointLightGlitter = 1.f; // the flames glitter on the wavelets
        }
    }

    // cold moonlight draft from the far tunnel end (rim light on the lurker) + faint fill
    {
        scene::Node& n = scene.root().createChild("tunnelLight");
        n.translation = {-1.6f, 2.0f, -10.5f};
        n.attach<scene::LightComponent>().light =
            fuhgl::render::Light::point({0.f, 0.f, 0.f}, {0.35f, 0.5f, 0.9f}, 5.f, 10.f);
        scene::Node& m = scene.root().createChild("moon");
        m.attach<scene::LightComponent>().light =
            fuhgl::render::Light::directional(fuhgl::math::normalize(Vec3{0.1f, -0.35f, 1.f}), {0.25f, 0.35f, 0.6f}, 0.015f);
    }

    // camera presets
    fuhgl::FirstPersonCamera cam;
    cam.fovY = fuhgl::math::radians(args.shot == 1 ? 38.f : 52.f);
    Vec3 camPos, camTarget;
    switch (args.shot) {
        case 1: camPos = {-0.9f, 1.42f, 3.5f}; camTarget = {0.6f, 1.3f, -0.7f}; break;   // zombie through the hot plume
        case 2: camPos = {-0.16f, 0.5f, 3.5f}; camTarget = {-0.1f, 0.45f, 1.0f}; break; // through the crystal ball
        case 3: camPos = {0.f, 0.55f, 2.7f}; camTarget = {0.f, 0.5f, 1.0f}; break;           // fire close-up
        default: camPos = {-0.55f, 0.95f, 4.15f}; camTarget = {0.15f, 0.85f, -0.6f}; break;
    }
    cam.position = camPos;
    {
        const Vec3 d = fuhgl::math::normalize(camTarget - camPos);
        cam.yaw = std::atan2(d.x, -d.z);
        cam.pitch = std::asin(d.y);
    }
    scene.root().createChild("camera").attach<scene::CameraComponent>().camera = &cam;

    // pre-simulate particles
    for (int i = 0; i < 180; ++i)
        for (particles::ParticleSystem* ps : systems) ps->update(1.f / 60.f);

    // --- sky / IBL ---
    fuhgl::Texture sky = makeCaveSky(64);
    fuhgl::render::Environment env;
    if (sky.id() != 0 && !env.createFromCubemap(sky, 16, 32, 64))
        std::fprintf(stderr, "zombie_cave: IBL bake failed\n");
    env.intensity = 0.25f;

    // --- renderer ---
    render::DeferredRenderer renderer;
    if (!renderer.create(args.width, args.height, 0)) {
        std::fprintf(stderr, "zombie_cave: renderer create failed\n");
        return 1;
    }
    renderer.setRenderScale(args.scale);
    renderer.setWaterReflectionScale(0.5f);
    renderer.enableCsmShadows(1024, 3);
    renderer.setPointShadowRange(0.05f, 16.f);
    if (sky.id() != 0) renderer.setSkyCubemap(&sky);
    renderer.skyTop = {0.01f, 0.012f, 0.018f};
    renderer.skyBottom = {0.01f, 0.01f, 0.012f};

    fuhgl::render::Material gradeMat;
    float gradeTime = 0.f;
    if (compileFs(gradeMat, kGradeFrag)) {
        render::DeferredRenderer::PostPass grade;
        grade.name = "horrorGrade";
        grade.inputs = {"@chain"};
        grade.output = "graded";
        grade.fn = [&](fuhgl::render::RenderGraph::PassContext&) {
            renderer.drawFs(gradeMat, [&](fuhgl::Program& p) {
                p.setUniform(p.uniformLocation("uSrc"), 0);
                p.setUniform("uTime", gradeTime);
                p.setUniform("uAspect", static_cast<float>(args.width) / static_cast<float>(args.height));
            });
        };
        renderer.addPostPass(grade);
    }

    const char* shotNames[4] = {"wide", "haze", "glass", "fire"};
    const char* shotName = shotNames[std::clamp(args.shot, 0, 3)];
    const std::string out = args.prefix + "_" + shotName + ".png";
    const float dt = 1.f / 60.f;
    for (int i = 0; i < args.frames; ++i) {
        for (auto& c : scene.root().children())
            if (auto* fc = c->find<scene::FireComponent>()) fc->update(dt);
        for (particles::ParticleSystem* ps : systems) ps->update(dt);
        if (auto* wc = scene.root().find<scene::WaterComponent>()) wc->surface.update(dt);
        gradeTime += 0.37f;
        scene::FrameData frame;
        scene.fillFrame(frame, nullptr, args.width, args.height);
        if (!args.hazeOn) frame.effects.disable(render::Effect::HeatHaze);
        frame.effects.applyTo(renderer);
        frame.view.env = &env;
        frame.view.ambient = {0.004f, 0.005f, 0.008f};
        frame.view.fogColor = {0.012f, 0.012f, 0.016f};
        frame.view.fogDensity = 0.04f;
        renderer.setFires(&frame.fires);
        renderer.setGlass(&frame.glass);
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                        frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface);
        renderer.setFires(nullptr);
        renderer.setGlass(nullptr);
    }
    fuhgl::gl::flush();

    renderer.output().bind();
    std::vector<unsigned char> pixels(static_cast<std::size_t>(args.width) * args.height * 4, 0);
    fuhgl::gl::readPixels(0, 0, args.width, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE,
                          pixels.data());
    if (!fuhglgraphics::screenshot::writePng(out.c_str(), pixels.data(), args.width, args.height)) {
        std::fprintf(stderr, "zombie_cave: failed to write %s\n", out.c_str());
        return 1;
    }
    std::fprintf(stderr, "zombie_cave: wrote %s (%dx%d, %d frames, GL %d.%d %s)\n", out.c_str(), args.width,
                 args.height, args.frames, fuhgl::gl::version().major, fuhgl::gl::version().minor,
                 fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
