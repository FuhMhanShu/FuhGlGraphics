// Apocalypse showcase: one big golden-hour landscape that puts most of the library into a
// single frame — and then lets it fall apart.
//
// A mountain lake under a low sun: ridged snow-capped peaks, a cumulus sky (cubemap + IBL),
// god rays breaking past the summits, volumetric haze, Gerstner water mirroring the peaks
// (G13 planar reflection), G37 procedural trees and shrubs with backlit leaves (G33 SSS)
// and a meadow of instanced grass (F24). On the left shore a small village burns: G44
// volumetric blackbody fires on the roofs, burning trees, heavy soot plumes (alpha
// particles) and embers (blackbody-cooled streaks) drifting in the wind, flickering fire
// light. A horde of G32 procedural zombies (humangen -> zombify -> walk pose) streams out
// of the burning village across the meadow toward the camera.
//
// Exercises: deferred renderer (G3), G9 scene graph, CSM shadows, IBL, god rays, volumetric
// fog, bloom, SSAO, SSR, heat haze, TAA + upscale + ACES, a G40 custom grade pass.
// Headless (surfaceless EGL) -> PNG for docs/images/.
//
// Usage: fuhglgraphics_apocalypse_showcase --out apocalypse.png [--width 1920] [--height 1080]
//          [--frames 24] [--scale 1.0] [--res 1.0] [--zombies 90] [--calm]
//   --calm: the same valley before the end (no zombies, no fire, no smoke)
//   --res:  zombie/tree mesh resolution factor (CI smoke test uses a small value)
// Exit code 2 when no headless GL context is available.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/procedural/grass.hpp>
#include <fuhglgraphics/procedural/hairgen.hpp>
#include <fuhglgraphics/procedural/house.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>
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
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {

using fuhgl::math::Vec3;
namespace pg = fuhglgraphics::procedural;

struct Args {
    std::string out = "apocalypse.png";
    int width = 1920, height = 1080, frames = 24;
    float scale = 1.f, res = 1.f;
    int zombies = 90;
    bool calm = false, vol = true, fog = true, rays = true;
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) a.out = argv[++i];
        else if (std::strcmp(argv[i], "--width") == 0 && i + 1 < argc) a.width = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--height") == 0 && i + 1 < argc) a.height = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) a.frames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--scale") == 0 && i + 1 < argc) a.scale = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--res") == 0 && i + 1 < argc) a.res = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--zombies") == 0 && i + 1 < argc) a.zombies = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--calm") == 0) a.calm = true;
        else if (std::strcmp(argv[i], "--no-vol") == 0) a.vol = false;
        else if (std::strcmp(argv[i], "--no-fog") == 0) a.fog = false;
        else if (std::strcmp(argv[i], "--no-rays") == 0) a.rays = false;
    }
    return a;
}

float sstep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
Vec3 mix(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }

// --- layout (world units = meters; the camera looks toward -Z) ------------------------
constexpr float kLakeX = 12.f, kLakeZ = -50.f, kLakeRx = 80.f, kLakeRz = 42.f; // lake ellipse
constexpr float kWater = 0.f;                                                   // lake level
constexpr float kVillageX = -52.f, kVillageZ = -22.f;                           // burning village

// --- terrain height field --------------------------------------------------------------
struct Landscape {
    fuhgl::math::Noise n1{3u}, n2{17u}, n3{29u};

    // ridged multifractal: sharp crests, the look of eroded granite ridges
    float ridged(float x, float z) const {
        float sum = 0.f, amp = 1.f, freq = 1.f, norm = 0.f, w = 1.f;
        for (int o = 0; o < 6; ++o) {
            float r = 1.f - std::fabs(n2.perlin3(x * freq, 0.37f, z * freq) * 1.6f);
            r = std::max(r, 0.f);
            r *= r;
            sum += r * amp * w;
            w = std::clamp(r * 1.2f, 0.f, 1.f);
            norm += amp;
            amp *= 0.5f;
            freq *= 2.05f;
        }
        return sum / norm;
    }

    // lake mask: 1 inside the basin, 0 outside (soft shore)
    float lakeMask(float x, float z) const {
        const float wob = 0.10f * n3.fbm3(x * 0.03f, 0.f, z * 0.03f, 3);
        const float e = std::sqrt(((x - kLakeX) / kLakeRx) * ((x - kLakeX) / kLakeRx) +
                                  ((z - kLakeZ) / kLakeRz) * ((z - kLakeZ) / kLakeRz)) + wob;
        return 1.f - sstep(0.82f, 1.08f, e);
    }

    float height(float x, float z) const {
        // rolling meadow
        float h = 1.6f + 2.2f * n1.fbm3(x * 0.011f, 0.5f, z * 0.011f, 4) + 0.5f * n1.fbm3(x * 0.07f, 3.1f, z * 0.07f, 2);
        h = std::max(h, 0.7f);
        // the knoll the camera stands on: the horde climbs it toward the viewer
        h += 9.f * std::exp(-((x - 22.f) * (x - 22.f) + (z - 70.f) * (z - 70.f)) / (50.f * 50.f));
        // the village sits on a low terrace on the left shore
        const float dv = std::hypot(x - kVillageX, z - kVillageZ);
        h = mix(Vec3{h, 0, 0}, Vec3{2.4f, 0, 0}, 1.f - sstep(14.f, 30.f, dv)).x;
        // lake basin
        const float lk = lakeMask(x, z);
        h = h * (1.f - lk) + (-7.f + 2.f * n3.fbm3(x * 0.02f, 1.f, z * 0.02f, 2)) * lk;
        // mountain range behind the lake: rises steeply from the far shore
        const float far = sstep(-92.f, -165.f, z);
        const float massif = 0.55f + 0.45f * sstep(-0.25f, 0.35f, n1.fbm3(x * 0.004f, 7.f, z * 0.004f, 2));
        // a saddle where the sun sets: it sinks into the notch between two summits
        const float notch = 1.f - 0.5f * std::exp(-(x - 24.f) * (x - 24.f) / (26.f * 26.f));
        h += far * massif * notch * (16.f + 120.f * ridged(x * 0.0065f, z * 0.0065f));
        // flanking ridges left and right of the valley frame the view
        const float side = sstep(70.f, 150.f, std::fabs(x - 10.f)) * sstep(60.f, -40.f, z);
        h += side * (10.f + 70.f * ridged(x * 0.009f + 3.f, z * 0.009f));
        return h;
    }
};

// heightfield mesh with baked material colors: meadow, dry grass, mud shore, scree, rock,
// snow (slope + altitude + noise), plus scorched earth around the fires and a trampled track
fuhgl::render::MeshData buildTerrain(const Landscape& L, float x0, float z0, float x1, float z1, int nx, int nz,
                                     bool calm) {
    fuhgl::render::MeshData d;
    std::vector<float> hs(static_cast<std::size_t>(nx + 1) * (nz + 1));
    for (int j = 0; j <= nz; ++j)
        for (int i = 0; i <= nx; ++i) {
            const float x = x0 + (x1 - x0) * i / nx, z = z0 + (z1 - z0) * j / nz;
            hs[static_cast<std::size_t>(j) * (nx + 1) + i] = L.height(x, z);
        }
    const float dx = (x1 - x0) / nx, dz = (z1 - z0) / nz;
    auto H = [&](int i, int j) {
        i = std::clamp(i, 0, nx);
        j = std::clamp(j, 0, nz);
        return hs[static_cast<std::size_t>(j) * (nx + 1) + i];
    };
    const fuhgl::math::Noise cn(41u);
    d.vertices.reserve(static_cast<std::size_t>(nx + 1) * (nz + 1) * 11);
    for (int j = 0; j <= nz; ++j)
        for (int i = 0; i <= nx; ++i) {
            const float x = x0 + dx * i, z = z0 + dz * j, h = H(i, j);
            const Vec3 n = fuhgl::math::normalize(Vec3{(H(i - 1, j) - H(i + 1, j)) / (2.f * dx), 1.f,
                                                       (H(i, j - 1) - H(i, j + 1)) / (2.f * dz)});
            const float k1 = cn.fbm3(x * 0.05f, 0.f, z * 0.05f, 3), k2 = cn.fbm3(x * 0.25f, 2.f, z * 0.25f, 2);
            Vec3 c = mix(Vec3{0.17f, 0.27f, 0.07f}, Vec3{0.34f, 0.35f, 0.12f}, sstep(-0.2f, 0.3f, k1)); // lush .. dry
            c = c * (0.85f + 0.3f * k2);
            c = mix(c, Vec3{0.24f, 0.20f, 0.14f}, 1.f - sstep(0.3f, 1.4f, h));        // mud at the shore
            c = mix(c, Vec3{0.20f, 0.19f, 0.17f}, 1.f - sstep(-3.f, -0.5f, h));       // lake bed
            const float rock = std::max(1.f - sstep(0.62f, 0.86f, n.y), sstep(30.f, 60.f, h + 12.f * k1));
            const Vec3 rockC = mix(Vec3{0.30f, 0.28f, 0.27f}, Vec3{0.42f, 0.39f, 0.36f}, sstep(-0.3f, 0.3f, k2));
            c = mix(c, rockC, rock);
            const float snow = sstep(70.f, 92.f, h + 25.f * k1) * sstep(0.3f, 0.55f, n.y);
            c = mix(c, Vec3{0.93f, 0.95f, 0.99f}, snow);
            if (!calm) {
                // trampled, muddy track of the horde and scorched earth around the village
                const float track = 1.f - sstep(4.f, 11.f, std::fabs((x - kVillageX) * 0.55f + (z - kVillageZ) * -0.83f));
                const float alongT = sstep(-30.f, 10.f, z);
                c = mix(c, Vec3{0.20f, 0.16f, 0.11f} * (0.8f + 0.4f * k2), track * alongT * 0.75f * (h > 0.6f ? 1.f : 0.f));
                const float burn = 1.f - sstep(16.f, 34.f, std::hypot(x - kVillageX, z - kVillageZ) + 10.f * k1);
                c = mix(c, Vec3{0.045f, 0.04f, 0.035f}, burn * 0.9f);
            }
            d.vertices.insert(d.vertices.end(), {x, h, z, n.x, n.y, n.z, c.x, c.y, c.z, x * 0.1f, z * 0.1f});
        }
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            const unsigned a = static_cast<unsigned>(j * (nx + 1) + i), b = a + 1, c = a + nx + 1, e = c + 1;
            d.indices.insert(d.indices.end(), {a, c, b, b, c, e});
        }
    return d;
}

// --- sky: golden-hour gradient, towering cumulus lit from the sun side, a hot sun glow --
fuhgl::Texture makeSky(int size, const Vec3& sunDir) {
    fuhgl::Texture cube;
    if (!cube.create(fuhgl::Texture::Target::Cube)) return cube;
    cube.bind();
    const fuhgl::Texture::CubeFace order[6] = {
        fuhgl::Texture::CubeFace::PosX, fuhgl::Texture::CubeFace::NegX, fuhgl::Texture::CubeFace::PosY,
        fuhgl::Texture::CubeFace::NegY, fuhgl::Texture::CubeFace::PosZ, fuhgl::Texture::CubeFace::NegZ,
    };
    const fuhgl::math::Noise cn(5u), wn(9u);
    std::vector<unsigned char> px(static_cast<std::size_t>(size) * size * 4);
    for (int face = 0; face < 6; ++face) {
        for (int j = 0; j < size; ++j)
            for (int i = 0; i < size; ++i) {
                const float u = 2.f * (i + 0.5f) / size - 1.f, v = 2.f * (j + 0.5f) / size - 1.f;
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
                const float cosSun = std::max(fuhgl::math::dot(dir, sunDir), 0.f);
                const float sunAmt = std::pow(cosSun, 5.f);
                const Vec3 horizon = mix(Vec3{0.62f, 0.62f, 0.66f}, Vec3{1.0f, 0.66f, 0.34f}, sunAmt);
                Vec3 col = mix(horizon, Vec3{0.16f, 0.30f, 0.58f}, std::pow(sstep(-0.02f, 0.55f, dir.y), 0.7f));
                if (dir.y < 0.f) col = mix(col, Vec3{0.30f, 0.27f, 0.25f}, std::min(1.f, -dir.y * 4.f));
                // cumulus: domain-warped fbm projected onto a cloud layer (flattened near the horizon)
                if (dir.y > -0.02f) {
                    const float t = 1.f / (dir.y + 0.12f);
                    const float px_ = dir.x * t * 1.3f, pz_ = dir.z * t * 1.3f;
                    const float wx = wn.fbm3(px_ * 0.5f, 0.f, pz_ * 0.5f, 3) * 1.6f;
                    const float d = cn.fbm3(px_ + wx, 0.3f, pz_ - wx, 6);
                    const float cov = sstep(0.02f, 0.30f, d) * sstep(-0.02f, 0.12f, dir.y);
                    const float thick = sstep(0.05f, 0.45f, d);
                    // lit edge toward the sun, grey-violet bellies, silver lining around the sun
                    const Vec3 lit = mix(Vec3{1.0f, 0.86f, 0.70f}, Vec3{1.0f, 0.75f, 0.45f}, sunAmt);
                    const Vec3 belly = Vec3{0.42f, 0.40f, 0.48f};
                    Vec3 cc = mix(lit, belly, thick * (1.f - 0.6f * sunAmt));
                    cc += Vec3{1.0f, 0.8f, 0.5f} * (std::pow(cosSun, 40.f) * (1.f - thick) * 1.5f);
                    col = mix(col, cc, cov * 0.95f);
                }
                col += Vec3{1.0f, 0.62f, 0.30f} * (std::pow(cosSun, 900.f) * 12.f + std::pow(cosSun, 30.f) * 0.9f);
                unsigned char* p = px.data() + (static_cast<std::size_t>(j) * size + i) * 4;
                p[0] = static_cast<unsigned char>(std::min(255.f, col.x * 255.f));
                p[1] = static_cast<unsigned char>(std::min(255.f, col.y * 255.f));
                p[2] = static_cast<unsigned char>(std::min(255.f, col.z * 255.f));
                p[3] = 255;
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

// --- G32 zombie: human blueprint -> zombify -> walk pose (some with reaching arms) ------
fuhgl::render::MeshData zombieMesh(unsigned seed, pg::Sex sex, float age, int res, float walkT, bool reach) {
    pg::HumanTraits t;
    t.sex = sex;
    t.ageYears = age;
    t.skinTone = 0.2f + 0.6f * static_cast<float>(seed % 7) / 6.f;
    t.hairTone = 0.1f + 0.15f * static_cast<float>(seed % 3);
    t.bodyFat = 0.15f + 0.1f * static_cast<float>(seed % 4);
    pg::HumanBlueprint bp = pg::deriveHumanBlueprint(t, seed);
    pg::Skeleton skel = pg::buildHumanSkeleton(bp);
    pg::Anatomy an = pg::deriveHumanAnatomy(bp);
    pg::HumanLook look = pg::deriveHumanLook(t, seed);
    pg::Gait gait = pg::deriveHumanGait(bp);
    pg::ZombieParams zp;
    zp.seed = seed;
    zp.decay = 0.75f + 0.25f * static_cast<float>(seed % 5) / 4.f;
    pg::zombifySkeleton(skel, zp);
    an = pg::zombifyAnatomy(an, skel, zp);
    look = pg::zombifyLook(look, zp);
    gait = pg::zombifyGait(gait, zp);
    std::vector<Vec3> pose = pg::creatureGaitPose(skel, gait, walkT, {});
    if (reach) { // arms stretched forward (+z) toward the living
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
            const Vec3 up = fuhgl::math::normalize(Vec3{sx * 0.15f, sd == 0 ? 0.05f : 0.2f, 1.f});
            const Vec3 fo = fuhgl::math::normalize(Vec3{-sx * 0.1f, sd == 0 ? -0.1f : 0.05f, 1.f});
            pose[e] = pose[s] + up * lu;
            pose[w] = pose[e] + fo * lf;
            pose[h] = pose[w] + fuhgl::math::normalize(Vec3{0.f, -1.f, 0.7f}) * lh;
        }
    }
    skel = pg::applyPose(skel, pose);
    pg::SurfaceMasks surf = pg::extractSurface(skel, an, res, {1.f, 1.f, 1.f});
    pg::paintHuman(surf, skel, bp, look, an);
    pg::appendMesh(surf.mesh, pg::generateHair(skel, bp, look, an, {}, seed));
    return surf.mesh;
}

// tints every vertex color of a mesh (houses come untextured: walls/roof/details get a palette)
void tint(fuhgl::render::MeshData& m, const Vec3& c, float charred) {
    for (std::size_t i = 0; i + 10 < m.vertices.size(); i += 11) {
        const float y = m.vertices[i + 1];
        // soot climbs the walls from the windows / roof: darker toward the top when burning
        const float s = 1.f - charred * (0.55f + 0.45f * sstep(0.5f, 5.f, y));
        m.vertices[i + 6] = c.x * s;
        m.vertices[i + 7] = c.y * s;
        m.vertices[i + 8] = c.z * s;
    }
}

// apocalyptic grade (G40 custom post pass on the tonemapped image): warm fire highlights,
// teal-tinted shadows, a touch of desaturation, heavy vignette, film grain
constexpr const char* kGradeFrag = R"GLSL(#version 330 core
in vec2 vUV;
uniform sampler2D uSrc;
uniform float uTime;
uniform float uAspect;
uniform float uStrength;
out vec4 FragColor;
float hash(vec2 p) { p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }
void main() {
    vec3 c = texture(uSrc, vUV).rgb;
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    vec3 shadows = mix(vec3(l), c, 0.7) * vec3(0.88, 0.98, 1.06);
    vec3 highs = c * vec3(1.06, 0.98, 0.88);
    vec3 g = mix(shadows, highs, smoothstep(0.05, 0.6, l));
    g = mix(vec3(l), g, 1.08);                               // a little punch back
    g = (g - 0.5) * 1.06 + 0.5;                              // contrast
    c = mix(c, max(g, 0.0), uStrength);
    vec2 q = (vUV - 0.5) * vec2(uAspect, 1.0);
    c *= mix(1.0, smoothstep(1.25, 0.35, length(q) * 1.1), 0.75 * uStrength);
    c += (hash(vUV * vec2(1931.0, 1213.0) + uTime) - 0.5) * 0.02 * uStrength;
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
        std::fprintf(stderr, "apocalypse: grade shader: %s %s\n", vs.infoLog().c_str(), fs.infoLog().c_str());
        return false;
    }
    mat.program().attach(vs);
    mat.program().attach(fs);
    return mat.program().link();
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
    if (!window.create("fuhglgraphics_apocalypse_showcase", 64, 64)) {
        std::fprintf(stderr, "apocalypse: no GL context (headless without EGL?)\n");
        return 77; // ctest: skipped
    }
    if (!fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "apocalypse: context below GL 3.3\n");
        return 77; // ctest: skipped
    }
    const auto t0 = std::chrono::steady_clock::now();
    auto ms = [&] {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    };

    // the sun stands low over the range, slightly right of the view axis: its rays break
    // past the peaks toward the camera
    const Vec3 sunDir = fuhgl::math::normalize(Vec3{0.02f, 0.16f, -0.987f});
    const Landscape L;

    // camera on a rise above the meadow, the lake and the range ahead
    const Vec3 camPos{16.f, L.height(16.f, 50.f) + 3.f, 50.f};
    const Vec3 camTarget{-10.f, 5.f, -90.f};

    scene::Scene scene;
    auto addNode = [&](const std::string& name, fuhgl::render::Mesh* mesh, const Vec3& pos, float yaw,
                       const Vec3& scale, float rough, std::uint32_t mat, bool shadow = true) -> scene::MeshEntry& {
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

    // --- terrain: near grid + a coarse far grid for the range (both baked colors) ---------
    fuhgl::render::Mesh terrainNear, terrainFar;
    terrainNear.setMeshData(buildTerrain(L, -170.f, -130.f, 170.f, 75.f, 340, 205, args.calm));
    terrainFar.setMeshData(buildTerrain(L, -420.f, -420.f, 420.f, -128.f, 280, 146, args.calm));
    addNode("terrainNear", &terrainNear, {}, 0.f, {1.f, 1.f, 1.f}, 0.95f, 1, true);
    addNode("terrainFar", &terrainFar, {}, 0.f, {1.f, 1.f, 1.f}, 0.9f, 1, true);
    std::fprintf(stderr, "apocalypse: terrain %.0f ms\n", ms());

    // --- G13 lake: calm evening water mirroring the peaks ---------------------------------
    {
        scene::Node& wn = scene.root().createChild("lake");
        wn.translation = {kLakeX, kWater, kLakeZ};
        auto& wc = wn.attach<scene::WaterComponent>();
        if (wc.surface.create(200, 200.f)) {
            wc.surface.waves = {{{1.f, 0.2f}, 0.05f, 9.f, 1.4f, 0.4f, 0.f},
                                {{0.6f, 0.8f}, 0.035f, 5.f, 1.1f, 0.35f, 1.3f},
                                {{-0.4f, 0.9f}, 0.02f, 2.6f, 0.8f, 0.3f, 2.1f}};
            wc.surface.reflectionStrength = 1.f;
            wc.surface.distortion = 0.012f;
            wc.surface.foamStrength = 0.25f;
            wc.surface.shoreFoamWidth = 0.35f;
            wc.surface.deepColor = {0.01f, 0.03f, 0.05f};
            wc.surface.shallowColor = {0.09f, 0.17f, 0.17f};
            wc.surface.glintPower = 700.f;
            wc.surface.pointLightGlitter = args.calm ? 0.f : 1.f; // the fires glitter on the water
            wc.surface.detailFadeDistance = 160.f;
        }
    }

    // --- G37 vegetation: a handful of species, instanced as nodes ------------------------
    std::vector<std::unique_ptr<Plant>> plants;
    {
        struct Kind { float temp, hum, dens; unsigned seed; pg::PlantHabit habit; float scale; };
        const Kind kinds[] = {
            {0.55f, 0.55f, 0.2f, 11u, pg::PlantHabit::Tree, 1.f},  {0.55f, 0.6f, 0.6f, 22u, pg::PlantHabit::Tree, 1.1f},
            {0.25f, 0.55f, 0.4f, 44u, pg::PlantHabit::Tree, 1.2f}, {0.22f, 0.6f, 0.6f, 45u, pg::PlantHabit::Tree, 1.3f},
            {0.55f, 0.7f, 0.1f, 51u, pg::PlantHabit::Tree, 1.f},   {0.55f, 0.55f, 0.f, 201u, pg::PlantHabit::Shrub, 1.f},
            {0.30f, 0.5f, 0.f, 202u, pg::PlantHabit::Shrub, 1.f},
        };
        pg::VegetationGenerator gen;
        for (const Kind& k : kinds) {
            pg::EcoEnvironment eco;
            eco.temperature = k.temp;
            eco.humidity = k.hum;
            eco.standDensity = k.dens;
            eco.windDir = fuhgl::math::normalize(Vec3{1.f, 0.f, 0.3f});
            eco.windExposure = 0.1f;
            eco.season = 0.15f; // late summer: a first hint of yellow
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
    std::fprintf(stderr, "apocalypse: %zu plant species %.0f ms\n", plants.size(), ms());

    std::mt19937 rng(1337u);
    std::uniform_real_distribution<float> uni(0.f, 1.f);
    auto nearHorde = [&](float x, float z) { // the horde's corridor from the village to the camera
        const float t = std::clamp(((x - kVillageX) * 0.55f + (z - kVillageZ) * 0.83f) / 75.f, 0.f, 1.f);
        const float px = kVillageX + (camPos.x - 4.f - kVillageX) * t, pz = kVillageZ + (camPos.z - 8.f - kVillageZ) * t;
        return std::hypot(x - px, z - pz) < 9.f + 10.f * t;
    };
    std::vector<Vec3> burningTrees;
    int trees = 0;
    for (int i = 0; i < 12000 && trees < 320; ++i) {
        const float x = -150.f + 300.f * uni(rng), z = -112.f + 180.f * uni(rng);
        const float h = L.height(x, z);
        if (h < 0.9f || h > 40.f || L.lakeMask(x, z) > 0.05f) continue;
        if (std::hypot(x - camPos.x, z - camPos.z) < 14.f) continue;
        // keep the view corridor over the lake to the range open
        const float vx = x - camPos.x, vz = z - camPos.z;
        const float ang = std::atan2(vx, -vz);
        if (std::fabs(ang + 0.1f) < 0.3f && z > -100.f && z < 20.f) continue;
        if (!args.calm && nearHorde(x, z)) continue;
        const float dv = std::hypot(x - kVillageX, z - kVillageZ);
        if (dv < 15.f) continue;
        const bool shrub = uni(rng) < 0.3f;
        const std::size_t kind = shrub ? 5 + static_cast<std::size_t>(uni(rng) * 2.f) % 2
                                       : static_cast<std::size_t>(uni(rng) * 5.f) % 5;
        const float s = 0.8f + 0.5f * uni(rng);
        const bool burnt = !args.calm && dv < 34.f && !shrub;
        scene::Node& n = scene.root().createChild("plant" + std::to_string(trees));
        n.translation = {x, h - 0.15f, z};
        n.scale = {s, s, s};
        n.rotation = fuhgl::math::fromAxisAngle(uni(rng) * 6.283f, {0.f, 1.f, 0.f});
        auto& mc = n.attach<scene::MeshComponent>();
        scene::MeshEntry& be = mc.addMesh(&plants[kind]->branches);
        be.roughness = 0.9f;
        be.materialId = 4;
        if (burnt) be.albedo = {0.12f, 0.1f, 0.09f};
        if (!burnt || uni(rng) < 0.4f) { // some burnt trees still carry a scorched crown
            scene::MeshEntry& le = mc.addMesh(&plants[kind]->leaves);
            le.roughness = 0.7f;
            le.subsurface = burnt ? 0.f : 0.2f;
            le.materialId = 8;
            if (burnt) le.albedo = {0.35f, 0.18f, 0.06f};
            if (burnt && burningTrees.size() < 3)
                burningTrees.push_back({x, h + plants[kind]->height * s * 0.55f, z});
        }
        ++trees;
    }
    std::fprintf(stderr, "apocalypse: %d plants placed\n", trees);

    // --- G37 grass: meadow + dry tufts, one instanced draw per kind (F24), dense in front
    // of the camera and thinning out with distance ------------------------------------
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> grassMeshes;
    {
        const pg::GrassKind kinds[2] = {pg::GrassKind::Meadow, pg::GrassKind::Dry};
        scene::Node* layer[2];
        for (int k = 0; k < 2; ++k) {
            grassMeshes.push_back(std::make_unique<fuhgl::render::Mesh>());
            grassMeshes.back()->setMeshData(pg::makeGrassTuft(kinds[k], 7u + k, args.res < 0.5f ? 5 : 11));
            layer[k] = &scene.root().createChild(k == 0 ? "grassMeadow" : "grassDry");
            layer[k]->instancing.enabled = true;
            layer[k]->instancing.culled = true;
            layer[k]->instancing.layout = scene::InstanceLayout::Explicit;
            scene::MeshEntry& ge = layer[k]->attach<scene::MeshComponent>().addMesh(grassMeshes.back().get());
            ge.roughness = 0.8f;
            ge.castShadow = false;
            ge.subsurface = 0.15f;
            ge.materialId = 16;
        }
        const fuhgl::math::Noise kn(41u); // same noise as the terrain's lush/dry color
        const int cap = static_cast<int>(60000 * std::min(1.f, args.res));
        std::uniform_real_distribution<float> gx(-70.f, 90.f), gz(-30.f, 76.f);
        int total = 0;
        for (int i = 0; i < cap * 8 && total < cap; ++i) {
            const float x = gx(rng), z = gz(rng);
            const float dcam = std::hypot(x - camPos.x, z - camPos.z);
            if (uni(rng) > 18.f / (dcam + 4.f)) continue; // density falls off with distance
            const float h = L.height(x, z);
            if (h < 1.0f || L.lakeMask(x, z) > 0.01f) continue;
            if (!args.calm && std::hypot(x - kVillageX, z - kVillageZ) < 30.f) continue; // scorched
            if (!args.calm && nearHorde(x, z) && uni(rng) < 0.6f) continue;              // trampled
            const int k = kn.fbm3(x * 0.05f, 0.f, z * 0.05f, 3) + 0.15f * (uni(rng) - 0.5f) > 0.05f ? 1 : 0;
            const float s = (0.8f + 0.7f * uni(rng)) * (k == 1 ? 1.5f : 1.f) * (1.f + 0.6f * sstep(20.f, 70.f, dcam));
            layer[k]->instancing.transforms.push_back(fuhgl::math::translate({x, h - 0.03f, z}) *
                                                      fuhgl::math::rotateY(uni(rng) * 6.283f) *
                                                      fuhgl::math::scale({s, s * (0.8f + 0.5f * uni(rng)), s}));
            ++total;
        }
        std::fprintf(stderr, "apocalypse: %d grass tufts\n", total);
    }

    // --- the village on the left shore: some houses ablaze ------------------------------
    struct HouseParts {
        fuhgl::render::Mesh walls, details, roof, glass, doors;
    };
    std::vector<std::unique_ptr<HouseParts>> houses;
    std::vector<Vec3> roofFires;
    {
        pg::HouseGenerator hg;
        pg::BuildingContext ctx;
        ctx.temperature = 0.45f;
        ctx.humidity = 0.55f;
        ctx.wealth = 0.4f;
        ctx.density = 0.3f;
        ctx.era = pg::Era::Medieval;
        const float spots[][3] = {{-58.f, -30.f, 0.5f}, {-44.f, -32.f, -0.2f}, {-63.f, -15.f, 1.2f},
                                  {-48.f, -16.f, 0.25f}, {-37.f, -22.f, -0.6f}, {-70.f, -29.f, 0.9f}};
        int idx = 0;
        for (const auto& sp : spots) {
            pg::HouseGenerator::Params hp = pg::HouseGenerator::randomParams(pg::HouseStyle::Village, 9.f, 300u + idx, ctx);
            hp.interior = false;
            hp.floors = 1 + idx % 2;
            pg::HouseMesh hm = hg.generate(hp);
            const bool burning = !args.calm && idx != 3;
            const float ch = burning ? 0.8f : (args.calm ? 0.f : 0.35f);
            tint(hm.walls, Vec3{0.62f, 0.56f, 0.46f} * (0.9f + 0.1f * (idx % 3)), ch);
            tint(hm.details, {0.25f, 0.17f, 0.11f}, ch);
            tint(hm.roof, idx % 2 ? Vec3{0.36f, 0.16f, 0.10f} : Vec3{0.32f, 0.30f, 0.28f}, ch);
            tint(hm.doors, {0.30f, 0.2f, 0.12f}, ch);
            tint(hm.glass, {0.1f, 0.1f, 0.12f}, 0.f);
            auto hpPtr = std::make_unique<HouseParts>();
            hpPtr->walls.setMeshData(hm.walls);
            hpPtr->details.setMeshData(hm.details);
            hpPtr->roof.setMeshData(hm.roof);
            hpPtr->glass.setMeshData(hm.glass);
            hpPtr->doors.setMeshData(hm.doors);
            const float y = L.height(sp[0], sp[1]) - 0.1f;
            scene::Node& n = scene.root().createChild("house" + std::to_string(idx));
            n.translation = {sp[0], y, sp[1]};
            n.rotation = fuhgl::math::fromAxisAngle(sp[2], {0.f, 1.f, 0.f});
            auto& mc = n.attach<scene::MeshComponent>();
            for (fuhgl::render::Mesh* m : {&hpPtr->walls, &hpPtr->details, &hpPtr->roof, &hpPtr->doors}) {
                scene::MeshEntry& e = mc.addMesh(m);
                e.roughness = 0.85f;
                e.materialId = 40;
            }
            scene::MeshEntry& ge = mc.addMesh(&hpPtr->glass);
            ge.roughness = 0.1f;
            ge.materialId = 41;
            if (burning) ge.emissive = {2.4f, 0.75f, 0.18f}; // the rooms glow from the fire inside
            if (burning) roofFires.push_back({sp[0], y + 2.8f * hp.floors + 0.6f, sp[1]});
            houses.push_back(std::move(hpPtr));
            ++idx;
        }
    }
    std::fprintf(stderr, "apocalypse: village %.0f ms\n", ms());

    // --- the horde ----------------------------------------------------------------------
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> zombieMeshes;
    if (!args.calm && args.zombies > 0) {
        const int variants = std::min(args.zombies, 12);
        for (int v = 0; v < variants; ++v) {
            const int res = static_cast<int>((v < 4 ? 210.f : 130.f) * args.res);
            auto m = std::make_unique<fuhgl::render::Mesh>();
            m->setMeshData(zombieMesh(900u + 37u * v, v % 3 == 1 ? pg::Sex::Female : pg::Sex::Male, 24.f + 6.f * v,
                                      std::max(res, 40), 0.1f * v, v % 3 == 0));
            zombieMeshes.push_back(std::move(m));
        }
        std::fprintf(stderr, "apocalypse: %d zombie variants %.0f ms\n", variants, ms());
        // four lead zombies close to the camera, the rest stream out of the village
        struct Z { float x, z; int v; };
        std::vector<Z> zs = {{12.5f, 43.5f, 0}, {5.f, 39.f, 1}, {16.5f, 37.f, 2}, {1.f, 34.f, 3}};
        while (static_cast<int>(zs.size()) < args.zombies) {
            const float t = std::pow(uni(rng), 0.8f);
            const float bx = kVillageX + (camPos.x - 6.f - kVillageX) * t, bz = kVillageZ + (camPos.z - 16.f - kVillageZ) * t;
            const float spread = 3.f + 9.f * t;
            const float x = bx + (uni(rng) - 0.5f) * 2.f * spread, z = bz + (uni(rng) - 0.5f) * spread;
            if (L.height(x, z) < 0.8f) continue;
            bool clash = false;
            for (const Z& o : zs) clash |= std::hypot(o.x - x, o.z - z) < 1.1f;
            if (clash) continue;
            const int nv = static_cast<int>(zombieMeshes.size());
            const int pick = nv > 4 ? 4 + static_cast<int>(uni(rng) * (nv - 4)) % (nv - 4) : static_cast<int>(uni(rng) * nv) % nv;
            zs.push_back({x, z, pick});
        }
        for (std::size_t i = 0; i < zs.size(); ++i) {
            const Z& z = zs[i];
            const float yaw = std::atan2(camPos.x - z.x, camPos.z - z.z) + (uni(rng) - 0.5f) * 0.7f;
            const float s = 0.94f + 0.1f * uni(rng);
            scene::MeshEntry& e = addNode("zombie" + std::to_string(i), zombieMeshes[z.v % zombieMeshes.size()].get(),
                                          {z.x, L.height(z.x, z.z) - 0.04f, z.z}, yaw, {s, s, s}, 0.6f, 20);
            e.subsurface = 0.15f;
        }
        std::fprintf(stderr, "apocalypse: %zu zombies\n", zs.size());
    }

    // --- fire, smoke, embers -------------------------------------------------------------
    std::vector<particles::ParticleSystem*> systems;
    if (!args.calm) {
        int fi = 0;
        auto addFire = [&](const Vec3& p, float radius, float height, float light, float range) {
            scene::Node& n = scene.root().createChild("fire" + std::to_string(fi));
            n.translation = p;
            auto& fc = n.attach<scene::FireComponent>();
            fc.fire.radius = radius;
            fc.fire.height = height;
            fc.fire.temperature = 1500.f;
            fc.fire.intensity = 1.f;
            fc.fire.turbulence = 1.2f;
            fc.fire.soot = 0.55f;
            fc.fire.plumeHeight = height * 2.2f;
            fc.fire.hazeStrength = 1.f;
            fc.fire.eddyScale = 0.07f * radius / 0.3f;
            fc.fire.seed = 7u + 13u * fi;
            fc.lightIntensity = light;
            fc.lightRange = range;
            // a towering soot plume leaning with the wind, embers streaking up through it
            {
                scene::Node& sn = scene.root().createChild("smoke" + std::to_string(fi));
                auto& em = sn.attach<scene::ParticleEmitterComponent>();
                em.config.position = p + Vec3{0.f, height * 0.9f, 0.f};
                em.config.spawnBox = {radius * 0.6f, 0.2f, radius * 0.6f};
                em.config.speed = 2.2f;
                em.config.spread = 0.35f;
                em.config.rate = 10.f;
                em.config.lifetime = 12.f;
                em.config.size = radius * 1.4f;
                em.config.grow = 0.55f;
                em.config.color = {0.03f, 0.027f, 0.025f};
                em.config.alpha = 0.11f;
                em.config.gravity = 0.45f;
                em.config.wind = {0.5f, 0.f, 0.05f};
                em.config.drag = 0.35f;
                em.config.seed = 31u + fi;
                em.config.blend = particles::BlendMode::Alpha;
                if (em.system.create(2048, em.config)) systems.push_back(&em.system);
            }
            {
                scene::Node& en = scene.root().createChild("embers" + std::to_string(fi));
                auto& em = en.attach<scene::ParticleEmitterComponent>();
                em.config.position = p + Vec3{0.f, height * 0.4f, 0.f};
                em.config.spawnBox = {radius * 0.7f, 0.3f, radius * 0.7f};
                em.config.speed = 4.5f;
                em.config.spread = 0.6f;
                em.config.rate = 40.f;
                em.config.lifetime = 2.6f;
                em.config.size = 0.05f;
                em.config.grow = 0.f;
                em.config.color = {3.f, 3.f, 3.f};
                em.config.alpha = 1.f;
                em.config.gravity = 1.2f;
                em.config.wind = {1.2f, 0.f, 0.3f};
                em.config.drag = 0.8f;
                em.config.temperature = 1800.f;
                em.config.streak = 0.04f;
                em.config.seed = 77u + fi;
                em.config.blend = particles::BlendMode::Additive;
                if (em.system.create(2048, em.config)) systems.push_back(&em.system);
            }
            ++fi;
        };
        for (const Vec3& p : roofFires) addFire(p, 3.2f, 9.f, 900.f, 45.f);
        for (const Vec3& p : burningTrees) addFire(p, 1.6f, 4.5f, 350.f, 25.f);
        // a burning cart in the middle of the horde's path, close enough to see the flames
        const float cx = -16.f, cz = 4.f;
        addFire({cx, L.height(cx, cz), cz}, 0.9f, 2.6f, 260.f, 22.f);
        std::fprintf(stderr, "apocalypse: %d fires\n", fi);
    }

    // --- lights, sky, effects -----------------------------------------------------------
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional(-sunDir, {1.0f, 0.62f, 0.36f}, 3.4f);
    // cool sky fill from behind the camera: the backlit horde keeps some shape
    scene.root().createChild("skyFill").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional(fuhgl::math::normalize(Vec3{-0.2f, -0.45f, -0.87f}), {0.55f, 0.62f, 0.8f}, 0.9f);
    fuhgl::Texture sky = makeSky(256, sunDir);
    fuhgl::render::Environment env;
    if (sky.id() != 0 && !env.createFromCubemap(sky, 16, 32, 64)) std::fprintf(stderr, "apocalypse: IBL bake failed\n");
    env.intensity = 0.65f;

    auto& fx = scene.root().effects;
    for (render::Effect e : {render::Effect::Taa, render::Effect::Upscale, render::Effect::Tonemap, render::Effect::Ibl,
                             render::Effect::CsmShadows, render::Effect::Ssao, render::Effect::Ssr,
                             render::Effect::Bloom, render::Effect::VolumetricFog, render::Effect::Particles,
                             render::Effect::Water, render::Effect::Subsurface, render::Effect::Fire,
                             render::Effect::HeatHaze})
        fx.enable(e);
    // the params are applied to the MERGED frame params after fillFrame: the per-node merge
    // lets children with default Effects overwrite root params
    scene::EffectParams prm = fx.params;
    prm.exposure = 1.0f;
    prm.taaBlend = 0.1f;
    prm.shadowCenter = {-10.f, 10.f, -10.f};
    prm.shadowRadius = 120.f;
    prm.shadowZNear = 0.5f;
    prm.shadowZFar = 500.f;
    prm.ssaoRadius = 1.0f;
    prm.ssaoIntensity = 1.1f;
    prm.ssrMaxSteps = 32;
    prm.ssrMaxDist = 40.f;
    prm.ssrStrength = 0.5f;
    prm.bloomThreshold = 1.2f;
    prm.bloomStrength = 0.5f;
    prm.bloomRadius = 1.4f;
    prm.volumetricDensity = 0.0005f;
    prm.volumetricCloudiness = 0.5f;
    prm.volumetricHeightFalloff = 10.f;
    prm.volumetricNoiseScale = 14.f;
    prm.volumetricAnisotropy = 0.5f;
    prm.volumetricMaxDist = 220.f;
    prm.volumetricSteps = 32;
    prm.volumetricStrength = 0.5f;
    prm.volumetricPointLights = args.calm ? 0.f : 0.05f; // the fires light the smoky air
    prm.sssScale = 0.8f;
    prm.tonemapOperator = 0; // ACES

    fuhgl::FirstPersonCamera cam;
    cam.fovY = fuhgl::math::radians(54.f);
    cam.position = camPos;
    {
        const Vec3 d = fuhgl::math::normalize(camTarget - camPos);
        cam.yaw = std::atan2(d.x, -d.z);
        cam.pitch = std::asin(d.y);
    }
    cam.farPlane = 1500.f;
    scene.root().createChild("camera").attach<scene::CameraComponent>().camera = &cam;

    render::DeferredRenderer renderer;
    if (!renderer.create(args.width, args.height, 0)) {
        std::fprintf(stderr, "apocalypse: renderer create failed\n");
        return 1;
    }
    renderer.setRenderScale(args.scale);
    renderer.setWaterReflectionScale(0.5f);
    renderer.enableCsmShadows(2048, 4);
    if (sky.id() != 0) renderer.setSkyCubemap(&sky);
    renderer.skyTop = {0.16f, 0.30f, 0.58f};
    renderer.skyBottom = {1.0f, 0.66f, 0.34f};
    renderer.godRays.enabled = args.rays;
    renderer.godRays.strength = 0.3f;
    renderer.godRays.decay = 0.962f;
    renderer.godRays.samples = 64;

    fuhgl::render::Material gradeMat;
    float gradeTime = 0.f;
    if (compileFs(gradeMat, kGradeFrag)) {
        render::DeferredRenderer::PostPass grade;
        grade.name = "apocalypseGrade";
        grade.inputs = {"@chain"};
        grade.output = "graded";
        grade.fn = [&](fuhgl::render::RenderGraph::PassContext&) {
            renderer.drawFs(gradeMat, [&](fuhgl::Program& p) {
                p.setUniform(p.uniformLocation("uSrc"), 0);
                p.setUniform("uTime", gradeTime);
                p.setUniform("uAspect", static_cast<float>(args.width) / static_cast<float>(args.height));
                p.setUniform("uStrength", args.calm ? 0.5f : 1.f);
            });
        };
        renderer.addPostPass(grade);
    }

    // pre-simulate: plumes need their full height
    for (int i = 0; i < 600; ++i)
        for (particles::ParticleSystem* ps : systems) ps->update(1.f / 30.f);

    const float dt = 1.f / 60.f;
    for (int i = 0; i < args.frames; ++i) {
        for (auto& c : scene.root().children())
            if (auto* fc = c->find<scene::FireComponent>()) fc->update(dt);
        for (particles::ParticleSystem* ps : systems) ps->update(dt);
        for (auto& c : scene.root().children())
            if (auto* wc = c->find<scene::WaterComponent>()) wc->surface.update(dt);
        gradeTime += 0.37f;
        scene::FrameData frame;
        scene.fillFrame(frame, &cam, args.width, args.height);
        frame.effects.params = prm;
        frame.effects.params.shadowFilter = fuhgl::render::ShadowFilter::Pcss;
        frame.effects.params.shadowLightSize = 0.5f;
        if (!args.vol) frame.effects.disable(render::Effect::VolumetricFog);
        frame.effects.applyTo(renderer);
        frame.view.env = &env;
        frame.view.fogColor = args.calm ? Vec3{0.86f, 0.70f, 0.56f} : Vec3{0.62f, 0.48f, 0.38f};
        frame.view.fogDensity = !args.fog ? 0.f : args.calm ? 0.0007f : 0.0009f;
        renderer.setFires(&frame.fires);
        renderer.setInstanceBatches(&frame.instanceBatches);
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems, frame.lightProbes,
                        &frame.decals, frame.water, &frame.skins, &frame.subsurface);
        renderer.setFires(nullptr);
    }
    fuhgl::gl::flush();

    renderer.output().bind();
    std::vector<unsigned char> pixels(static_cast<std::size_t>(args.width) * args.height * 4, 0);
    fuhgl::gl::readPixels(0, 0, args.width, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, pixels.data());
    if (!screenshot::writePng(args.out.c_str(), pixels.data(), args.width, args.height)) {
        std::fprintf(stderr, "apocalypse: failed to write %s\n", args.out.c_str());
        return 1;
    }
    std::fprintf(stderr, "apocalypse: wrote %s (%dx%d, %d frames, %.0f ms, GL %d.%d %s)\n", args.out.c_str(),
                 args.width, args.height, args.frames, ms(), fuhgl::gl::version().major, fuhgl::gl::version().minor,
                 fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
