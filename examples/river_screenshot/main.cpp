// Water 2.0 showcase: a mountain river that finds its own way down a valley, plunges over
// two cliffs as waterfalls and runs into a lake.
//
// water::traceRiver() follows the steepest descent from a spring (meander noise, momentum,
// pits crossed), derives discharge / depth / Manning speed / width per sample, detects the
// waterfalls at the cliffs (ballistic curtains, plunge pools with foam) and builds the
// flow meshes; water::RiverCarver cuts bed, banks and pools into the height field. The
// river ribbon and the curtains are scene::FlowWaterComponents (flow-mapped ripples, SSR +
// sky reflection, absorption along the real water thickness, foam); the lake is the planar
// G13 water (mirrored banks, sharp sky). Spray + mist particles at the plunge pools, G37
// trees on the slopes, cloud sky + IBL, CSM, SSAO, bloom, volumetric light, TAA + ACES.
// Headless (surfaceless EGL) -> PNG for docs/images/.
//
// Usage: fuhglgraphics_river_screenshot --prefix water2 [--shot wide|falls|rapids|all]
//          [--width 1280] [--height 720] [--frames 16] [--scale 1.0] [--res 1.0]
//          [--flow 1.0] [--curtain-age <s>]
//   --flow scales the discharge (water::updateRiverFlow: drought < 1 < flood),
//   --curtain-age shows the waterfalls that many seconds after they started to fall.
// Exit code 2 when no headless GL context is available.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/procedural/grass.hpp>
#include <fuhglgraphics/procedural/vegetation.hpp>
#include <fuhglgraphics/water/river.hpp>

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

using fuhgl::math::Vec2;
using fuhgl::math::Vec3;
namespace pg = fuhglgraphics::procedural;
namespace wt = fuhglgraphics::water;

struct Args {
    std::string prefix = "water2";
    std::string shot = "all";
    int width = 1280, height = 720, frames = 16;
    float scale = 1.f, res = 1.f;
    float flow = 1.f, curtainAge = -1.f;
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--prefix") == 0 && i + 1 < argc) a.prefix = argv[++i];
        else if (std::strcmp(argv[i], "--shot") == 0 && i + 1 < argc) a.shot = argv[++i];
        else if (std::strcmp(argv[i], "--width") == 0 && i + 1 < argc) a.width = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--height") == 0 && i + 1 < argc) a.height = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) a.frames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--scale") == 0 && i + 1 < argc) a.scale = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--res") == 0 && i + 1 < argc) a.res = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--flow") == 0 && i + 1 < argc) a.flow = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--curtain-age") == 0 && i + 1 < argc) a.curtainAge = std::atof(argv[++i]);
    }
    return a;
}

float sstep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
Vec3 mix3(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }

// --- the valley: falls toward +z in terraces (two cliffs), lake at the bottom ----------
constexpr float kLakeX = 4.f, kLakeZ = 62.f, kLakeR = 34.f;

struct Valley {
    fuhgl::math::Noise n1{5u}, n2{11u};
    float center(float z) const { return 9.f * std::sin(z * 0.022f) + 4.f * std::sin(z * 0.061f + 1.f); }
    float height(float x, float z) const {
        // valley floor: gentle reaches between two cliffs (z = -42: 17 m, z = -105: 8 m)
        float floor = 3.f + 0.075f * std::max(30.f - z, 0.f);
        const float wob = 2.2f * std::sin(x * 0.17f + 0.6f) + 1.3f * std::sin(x * 0.41f); // the cliff line bends
        floor += 17.f * sstep(-40.f, -44.5f, z + wob) + 8.f * sstep(-103.f, -106.5f, z + 0.7f * wob);
        // the cliff edge is not a straight line: rock spurs
        floor += 1.2f * n1.fbm3(x * 0.08f, 0.f, z * 0.08f, 3);
        // walls: steep, rocky, higher further up
        const float d = std::fabs(x - center(z));
        const float wall = std::max(d - 16.f, 0.f);
        float h = floor + 0.4f * std::pow(wall, 1.22f) + 14.f * sstep(30.f, 70.f, d) * (0.6f + 0.4f * n2.fbm3(x * 0.02f, 1.f, z * 0.02f, 3) + 0.4f);
        h += 2.5f * n2.fbm3(x * 0.05f, 2.f, z * 0.05f, 4) * sstep(8.f, 20.f, d);
        // lake basin
        const float dl = std::hypot((x - kLakeX) / 1.25f, z - kLakeZ);
        const float lake = 1.f - sstep(kLakeR * 0.75f, kLakeR * 1.1f, dl);
        h = h * (1.f - lake) + (-4.f + 2.f * dl / kLakeR) * lake;
        return h;
    }
};

// terrain mesh from a (carved) height function, colors from slope/height/wetness
fuhgl::render::MeshData buildTerrain(const std::function<float(float, float)>& H, const wt::RiverCarver& carver,
                                     float x0, float z0, float x1, float z1, int nx, int nz) {
    fuhgl::render::MeshData d;
    std::vector<float> hs(static_cast<std::size_t>(nx + 1) * (nz + 1));
    for (int j = 0; j <= nz; ++j)
        for (int i = 0; i <= nx; ++i)
            hs[static_cast<std::size_t>(j) * (nx + 1) + i] = H(x0 + (x1 - x0) * i / nx, z0 + (z1 - z0) * j / nz);
    const float dx = (x1 - x0) / nx, dz = (z1 - z0) / nz;
    auto at = [&](int i, int j) { return hs[static_cast<std::size_t>(std::clamp(j, 0, nz)) * (nx + 1) + std::clamp(i, 0, nx)]; };
    const fuhgl::math::Noise cn(23u);
    for (int j = 0; j <= nz; ++j)
        for (int i = 0; i <= nx; ++i) {
            const float x = x0 + dx * i, z = z0 + dz * j, h = at(i, j);
            const Vec3 n = fuhgl::math::normalize(Vec3{(at(i - 1, j) - at(i + 1, j)) / (2.f * dx), 1.f,
                                                       (at(i, j - 1) - at(i, j + 1)) / (2.f * dz)});
            const float k1 = cn.fbm3(x * 0.06f, 0.f, z * 0.06f, 3), k2 = cn.fbm3(x * 0.3f, 1.f, z * 0.3f, 2);
            Vec3 c = mix3({0.16f, 0.26f, 0.08f}, {0.27f, 0.32f, 0.11f}, sstep(-0.2f, 0.3f, k1)) * (0.85f + 0.3f * k2);
            const float rock = 1.f - sstep(0.55f, 0.8f, n.y);
            const float strata = 0.5f + 0.5f * std::sin(h * 2.1f + 1.5f * k1); // bedded rock
            Vec3 rc = mix3({0.25f, 0.24f, 0.23f}, {0.40f, 0.37f, 0.33f}, sstep(-0.3f, 0.3f, k2));
            rc = rc * (0.8f + 0.3f * strata);
            c = mix3(c, rc, rock);
            // wet, dark river banks and gravel bars; the lake bed
            float surf = 0.f;
            const bool inRiver = carver.waterAt(x, z, &surf);
            if (inRiver || h < 0.4f) c = mix3({0.20f, 0.18f, 0.15f}, {0.33f, 0.31f, 0.27f}, sstep(-0.3f, 0.3f, k2));
            else {
                float s2 = 0.f;
                const bool near = carver.waterAt(x + 2.f, z, &s2) || carver.waterAt(x - 2.f, z, &s2) ||
                                  carver.waterAt(x, z + 2.f, &s2) || carver.waterAt(x, z - 2.f, &s2);
                if (near) c = c * 0.6f; // wet bank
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
                const float cs = std::max(fuhgl::math::dot(dir, sunDir), 0.f);
                Vec3 col = mix3({0.62f, 0.72f, 0.86f}, {0.18f, 0.38f, 0.74f}, std::pow(sstep(-0.02f, 0.6f, dir.y), 0.7f));
                if (dir.y < 0.f) col = mix3(col, {0.32f, 0.33f, 0.34f}, std::min(1.f, -dir.y * 4.f));
                if (dir.y > -0.02f) {
                    const float t = 1.f / (dir.y + 0.12f);
                    const float qx = dir.x * t * 1.2f, qz = dir.z * t * 1.2f;
                    const float w = wn.fbm3(qx * 0.5f, 0.f, qz * 0.5f, 3) * 1.5f;
                    const float d = cn.fbm3(qx + w, 0.3f, qz - w, 6);
                    const float cov = sstep(0.04f, 0.3f, d) * sstep(-0.02f, 0.12f, dir.y);
                    const Vec3 cc = mix3({1.f, 0.98f, 0.95f}, {0.55f, 0.58f, 0.66f}, sstep(0.08f, 0.45f, d));
                    col = mix3(col, cc, cov * 0.95f);
                }
                col += Vec3{1.f, 0.9f, 0.7f} * (std::pow(cs, 900.f) * 10.f + std::pow(cs, 40.f) * 0.5f);
                unsigned char* p = px.data() + (static_cast<std::size_t>(j) * size + i) * 4;
                p[0] = static_cast<unsigned char>(std::min(255.f, col.x * 255.f));
                p[1] = static_cast<unsigned char>(std::min(255.f, col.y * 255.f));
                p[2] = static_cast<unsigned char>(std::min(255.f, col.z * 255.f));
                p[3] = 255;
            }
        cube.setImageCubeFace(order[face], 0, fuhgl::gl::GL_RGBA8, size, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE,
                              px.data());
    }
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_R, fuhgl::gl::GL_CLAMP_TO_EDGE);
    return cube;
}

struct Plant {
    fuhgl::render::Mesh branches, leaves;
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
    if (!window.create("fuhglgraphics_river_screenshot", 64, 64)) {
        std::fprintf(stderr, "river: no GL context (headless without EGL?)\n");
        return 77; // ctest: skipped
    }
    if (!fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "river: context below GL 3.3\n");
        return 77; // ctest: skipped
    }
    const auto t0 = std::chrono::steady_clock::now();

    // --- the river finds its way ----------------------------------------------------------
    const Valley V;
    auto H0 = [&](float x, float z) { return V.height(x, z); };
    wt::RiverParams rp;
    rp.source = {V.center(-175.f), -175.f};
    rp.initialDir = {0.f, 1.f};
    rp.step = 1.2f;
    rp.sourceDischarge = 10.f;
    rp.dischargeGrowth = 0.08f;
    rp.sinkLevel = 0.05f;
    rp.fallMinHeight = 3.f;
    rp.fallMaxRun = 6.f;
    rp.meander = 0.4f;
    rp.seed = 3u;
    wt::River river = wt::traceRiver(H0, rp);
    std::fprintf(stderr, "river: %zu samples, %.0f m long, %.1f m drop, %zu falls, sink=%d\n", river.path.size(),
                 river.length, river.drop, river.falls.size(), river.reachedSink ? 1 : 0);
    for (const wt::Waterfall& wf : river.falls)
        std::fprintf(stderr, "river:   fall at (%.1f, %.1f, %.1f): %.1f m high, %.1f m wide, v0 %.1f m/s, throw %.1f m, impact %.1f m/s\n",
                     wf.lip.x, wf.lip.y, wf.lip.z, wf.height, wf.width, wf.speed, wf.throwDistance, wf.impactSpeed);
    const wt::RiverCarver carver(river); // the bed is carved for the reference flow
    if (args.flow != 1.f) {             // then the flow is animated over the fixed bed
        wt::RiverFlowState st;
        st.dischargeScale = std::max(args.flow, 0.05f);
        wt::updateRiverFlow(river, rp, st);
    }
    auto H = [&](float x, float z) { return carver.carve(x, z, V.height(x, z)); };

    scene::Scene scene;
    fuhgl::render::Mesh terrain, riverMesh, curtainMesh;
    const int res = std::max(80, static_cast<int>(300 * args.res));
    terrain.setMeshData(buildTerrain(H, carver, -120.f, -200.f, 120.f, 110.f, res, static_cast<int>(res * 1.3f)));
    riverMesh.setMeshData(river.surface);
    curtainMesh.setMeshData(river.curtains);
    {
        scene::MeshEntry& e = scene.root().createChild("terrain").attach<scene::MeshComponent>().addMesh(&terrain);
        e.roughness = 0.9f;
        e.materialId = 1;
    }
    wt::FlowWaterMaterial riverMat;
    {
        scene::Node& n = scene.root().createChild("river");
        auto& fw = n.attach<scene::FlowWaterComponent>();
        fw.mesh = &riverMesh;
        fw.material = riverMat;
        scene::Node& c = scene.root().createChild("falls");
        auto& fc = c.attach<scene::FlowWaterComponent>();
        fc.mesh = &curtainMesh;
        fc.material = riverMat;
        fc.material.foamStrength = 1.1f;
        fc.anim.curtain = true; // fall-time encoding: curtain wobble (+ start/stop front)
        if (args.curtainAge >= 0.f) wt::animateCurtain(fc.anim, args.curtainAge, 0.f);
    }
    {
        scene::Node& wn = scene.root().createChild("lake");
        wn.translation = {kLakeX, 0.f, kLakeZ};
        auto& wc = wn.attach<scene::WaterComponent>();
        if (wc.surface.create(160, 110.f)) {
            wc.surface.waves = {{{1.f, 0.3f}, 0.04f, 6.f, 1.2f, 0.4f, 0.f}, {{0.4f, 1.f}, 0.025f, 3.f, 0.9f, 0.3f, 1.1f}};
            wc.surface.foamStrength = 0.15f;
            wc.surface.shoreFoamWidth = 0.4f;
            wc.surface.deepColor = {0.01f, 0.04f, 0.05f};
            wc.surface.shallowColor = {0.08f, 0.20f, 0.19f};
            wc.surface.distortion = 0.01f;
            wc.surface.detailFadeDistance = 80.f;
        }
    }

    // --- spray + mist at the plunge pools -------------------------------------------------
    std::vector<particles::ParticleSystem*> systems;
    for (std::size_t k = 0; k < river.falls.size(); ++k) {
        const wt::Waterfall& wf = river.falls[k];
        {
            scene::Node& n = scene.root().createChild("mist" + std::to_string(k));
            auto& em = n.attach<scene::ParticleEmitterComponent>();
            em.config.position = wf.base + Vec3{0.f, 0.4f, 0.f};
            em.config.spawnBox = {wf.width * 0.4f, 0.2f, wf.width * 0.4f};
            em.config.speed = 1.2f + 0.1f * wf.impactSpeed;
            em.config.spread = 0.9f;
            em.config.rate = 26.f + 2.f * wf.height;
            em.config.lifetime = 3.5f;
            em.config.size = 0.5f;
            em.config.grow = 0.8f;
            em.config.color = {0.86f, 0.9f, 0.94f};
            em.config.alpha = 0.045f;
            em.config.gravity = 0.15f;
            em.config.wind = {0.3f, 0.f, 0.4f};
            em.config.drag = 0.8f;
            em.config.seed = 40u + static_cast<unsigned>(k);
            em.config.blend = particles::BlendMode::Alpha;
            if (em.system.create(2048, em.config)) systems.push_back(&em.system);
        }
        {
            scene::Node& n = scene.root().createChild("spray" + std::to_string(k));
            auto& em = n.attach<scene::ParticleEmitterComponent>();
            em.config.position = wf.base + Vec3{0.f, 0.2f, 0.f};
            em.config.spawnBox = {wf.width * 0.35f, 0.1f, wf.width * 0.3f};
            em.config.speed = 0.35f * wf.impactSpeed;
            em.config.spread = 1.f;
            em.config.rate = 90.f;
            em.config.lifetime = 0.9f;
            em.config.size = 0.03f;
            em.config.grow = 0.f;
            em.config.color = {0.9f, 0.93f, 0.95f};
            em.config.alpha = 0.6f;
            em.config.gravity = -9.f;
            em.config.drag = 0.4f;
            em.config.streak = 0.02f;
            em.config.seed = 60u + static_cast<unsigned>(k);
            em.config.blend = particles::BlendMode::Alpha;
            if (em.system.create(2048, em.config)) systems.push_back(&em.system);
        }
    }

    // --- trees on the slopes, grass on the reaches ---------------------------------------
    std::vector<std::unique_ptr<Plant>> plants;
    {
        pg::VegetationGenerator gen;
        const unsigned seeds[] = {44u, 45u, 11u, 22u};
        for (int k = 0; k < 4; ++k) {
            pg::EcoEnvironment eco;
            eco.temperature = k < 2 ? 0.22f : 0.5f;
            eco.humidity = 0.65f;
            eco.standDensity = 0.5f;
            eco.seed = seeds[k];
            pg::VegetationParams p = pg::VegetationGenerator::randomParams(eco, seeds[k]);
            if (args.res < 0.5f) p.sca.attractors = std::max(60, p.sca.attractors / 5);
            const pg::VegetationMesh vm = gen.generate(p);
            auto pl = std::make_unique<Plant>();
            pl->branches.setMeshData(vm.branches);
            pl->leaves.setMeshData(vm.leaves);
            plants.push_back(std::move(pl));
        }
    }
    std::mt19937 rng(9u);
    std::uniform_real_distribution<float> uni(0.f, 1.f);
    int trees = 0;
    for (int i = 0; i < 9000 && trees < static_cast<int>(260 * std::min(1.f, args.res + 0.2f)); ++i) {
        const float x = -110.f + 220.f * uni(rng), z = -190.f + 290.f * uni(rng);
        const float h = H(x, z);
        if (h < 1.5f) continue;
        float s = 0.f;
        bool wet = false;
        for (float o : {0.f, 4.f, -4.f, 7.f, -7.f}) wet = wet || carver.waterAt(x + o, z, &s) || carver.waterAt(x, z + o, &s);
        if (wet) continue;
        const float e = 1.2f;
        const float slope = std::hypot(H(x + e, z) - H(x - e, z), H(x, z + e) - H(x, z - e)) / (2.f * e);
        if (slope > 0.9f) continue;
        const std::size_t kind = static_cast<std::size_t>(uni(rng) * 4.f) % 4;
        const float sc = 0.8f + 0.5f * uni(rng);
        scene::Node& n = scene.root().createChild("tree" + std::to_string(trees));
        n.translation = {x, h - 0.2f, z};
        n.scale = {sc, sc, sc};
        n.rotation = fuhgl::math::fromAxisAngle(uni(rng) * 6.283f, {0.f, 1.f, 0.f});
        auto& mc = n.attach<scene::MeshComponent>();
        mc.addMesh(&plants[kind]->branches).roughness = 0.9f;
        scene::MeshEntry& le = mc.addMesh(&plants[kind]->leaves);
        le.roughness = 0.7f;
        le.subsurface = 0.2f;
        ++trees;
    }
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> grassMeshes;
    {
        grassMeshes.push_back(std::make_unique<fuhgl::render::Mesh>());
        grassMeshes.back()->setMeshData(pg::makeGrassTuft(pg::GrassKind::Meadow, 3u, args.res < 0.5f ? 5 : 11));
        scene::Node& gn = scene.root().createChild("grass");
        gn.instancing.enabled = true;
        gn.instancing.culled = true;
        gn.instancing.layout = scene::InstanceLayout::Explicit;
        const int cap = static_cast<int>(40000 * std::min(1.f, args.res));
        for (int i = 0; i < cap * 6 && static_cast<int>(gn.instancing.transforms.size()) < cap; ++i) {
            const float x = -60.f + 120.f * uni(rng), z = -120.f + 200.f * uni(rng);
            const float h = H(x, z);
            if (h < 0.6f) continue;
            float s = 0.f;
            if (carver.waterAt(x, z, &s)) continue;
            const float e = 1.f;
            if (std::hypot(H(x + e, z) - H(x - e, z), H(x, z + e) - H(x, z - e)) / (2.f * e) > 0.6f) continue;
            const float sc = 0.8f + 0.8f * uni(rng);
            gn.instancing.transforms.push_back(fuhgl::math::translate({x, h - 0.03f, z}) * fuhgl::math::rotateY(uni(rng) * 6.283f) *
                                               fuhgl::math::scale({sc, sc, sc}));
        }
        scene::MeshEntry& ge = gn.attach<scene::MeshComponent>().addMesh(grassMeshes.back().get());
        ge.castShadow = false;
        ge.roughness = 0.8f;
        ge.subsurface = 0.15f;
    }
    // boulders in the rapids and below the falls
    fuhgl::render::Mesh boulder = fuhgl::render::makeSphere(1.f)->buildMesh(14, {0.36f, 0.34f, 0.31f},
                                                                           fuhgl::render::SolidUv::Spherical);
    {
        int b = 0;
        for (std::size_t i = 0; i < river.path.size(); i += 3) {
            const wt::RiverPoint& p = river.path[i];
            if (p.foam < 0.25f || uni(rng) > 0.5f) continue;
            const Vec2 perp{-p.dir.y, p.dir.x};
            const float o = (uni(rng) - 0.5f) * p.width * 0.9f;
            const float x = p.pos.x + perp.x * o, z = p.pos.z + perp.y * o;
            const float s = 0.35f + 0.6f * uni(rng);
            scene::Node& n = scene.root().createChild("boulder" + std::to_string(b++));
            n.translation = {x, p.pos.y - 0.35f * s, z};
            n.scale = {s * 1.3f, s * 0.8f, s};
            n.rotation = fuhgl::math::fromAxisAngle(uni(rng) * 6.283f, {0.f, 1.f, 0.f});
            n.attach<scene::MeshComponent>().addMesh(&boulder).roughness = 0.45f; // wet stone
        }
    }
    std::fprintf(stderr, "river: scene built in %.0f ms (%d trees)\n",
                 std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), trees);

    // --- light, sky, effects -------------------------------------------------------------
    const Vec3 sunDir = fuhgl::math::normalize(Vec3{0.62f, 0.48f, 0.42f}); // front-right: the cliffs are lit
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional(-sunDir, {1.f, 0.88f, 0.72f}, 3.2f);
    fuhgl::Texture sky = makeSky(256, sunDir);
    fuhgl::render::Environment env;
    if (sky.id() != 0 && !env.createFromCubemap(sky, 16, 32, 64)) std::fprintf(stderr, "river: IBL bake failed\n");
    env.intensity = 0.8f;
    auto& fx = scene.root().effects;
    for (render::Effect e : {render::Effect::Taa, render::Effect::Upscale, render::Effect::Tonemap, render::Effect::Ibl,
                             render::Effect::CsmShadows, render::Effect::Ssao, render::Effect::Bloom,
                             render::Effect::VolumetricFog, render::Effect::Particles, render::Effect::Water,
                             render::Effect::Subsurface})
        fx.enable(e);
    scene::EffectParams prm = fx.params;
    prm.exposure = 1.05f;
    prm.taaBlend = 0.1f;
    prm.shadowCenter = {0.f, 10.f, -40.f};
    prm.shadowRadius = 140.f;
    prm.shadowZNear = 0.5f;
    prm.shadowZFar = 400.f;
    prm.ssaoRadius = 1.f;
    prm.ssaoIntensity = 1.1f;
    prm.bloomThreshold = 1.4f;
    prm.bloomStrength = 0.4f;
    prm.volumetricDensity = 0.0005f;
    prm.volumetricHeightFalloff = 14.f;
    prm.volumetricAnisotropy = 0.5f;
    prm.volumetricStrength = 0.5f;
    prm.volumetricMaxDist = 200.f;
    prm.volumetricSteps = 24;
    prm.tonemapOperator = 0;

    render::DeferredRenderer renderer;
    if (!renderer.create(args.width, args.height, 0)) {
        std::fprintf(stderr, "river: renderer create failed\n");
        return 1;
    }
    renderer.setRenderScale(args.scale);
    renderer.setWaterReflectionScale(0.5f);
    renderer.enableCsmShadows(2048, 4);
    if (sky.id() != 0) renderer.setSkyCubemap(&sky);
    renderer.skyTop = {0.18f, 0.38f, 0.74f};
    renderer.skyBottom = {0.62f, 0.72f, 0.86f};

    fuhgl::FirstPersonCamera cam;
    cam.farPlane = 900.f;
    scene.root().createChild("camera").attach<scene::CameraComponent>().camera = &cam;
    for (int i = 0; i < 240; ++i)
        for (particles::ParticleSystem* ps : systems) ps->update(1.f / 60.f);

    // --- shots -----------------------------------------------------------------------------
    struct Shot {
        const char* name;
        Vec3 pos, target;
        float fov;
    };
    std::vector<Shot> shots;
    const wt::Waterfall* big = nullptr;
    for (const wt::Waterfall& wf : river.falls)
        if (!big || wf.height > big->height) big = &wf;
    {
        // wide: from the lake shore up the valley, both falls in view
        const float cx = kLakeX + 22.f, cz = kLakeZ + 24.f;
        shots.push_back({"wide", {cx, H(cx, cz) + 7.f, cz}, {V.center(-60.f), 12.f, -70.f}, 50.f});
        if (big) {
            // falls: hovering over the river below the pool, looking up at the main waterfall
            const float fx2 = big->base.x + big->dir.x * 24.f, fz2 = big->base.z + big->dir.y * 24.f;
            float ws = big->base.y;
            carver.waterAt(fx2, fz2, &ws);
            shots.push_back({"falls", {fx2, ws + 3.f, fz2},
                             {big->lip.x, big->base.y + big->height * 0.5f, big->lip.z}, 56.f});
        }
        // rapids: low over the water right below the main fall, looking downstream
        if (big) {
            const std::size_t i0 = std::min(river.path.size() - 1, static_cast<std::size_t>(big->pathIndex) + 30);
            const wt::RiverPoint& p = river.path[i0];
            const std::size_t i1 = std::min(river.path.size() - 1, i0 + 35);
            shots.push_back({"rapids", {p.pos.x - p.dir.y * 3.f, p.pos.y + 2.2f, p.pos.z + p.dir.x * 3.f},
                             {river.path[i1].pos.x, river.path[i1].pos.y, river.path[i1].pos.z}, 62.f});
        }
    }
    const float dt = 1.f / 60.f;
    bool ok = true;
    for (const Shot& sh : shots) {
        if (args.shot != "all" && args.shot != sh.name) continue;
        cam.position = sh.pos;
        cam.fovY = fuhgl::math::radians(sh.fov);
        const Vec3 d = fuhgl::math::normalize(sh.target - sh.pos);
        cam.yaw = std::atan2(d.x, -d.z);
        cam.pitch = std::asin(d.y);
        for (int f = 0; f < args.frames; ++f) {
            for (auto& c : scene.root().children()) {
                if (auto* fw = c->find<scene::FlowWaterComponent>()) fw->update(dt);
                if (auto* wc = c->find<scene::WaterComponent>()) wc->surface.update(dt);
            }
            for (particles::ParticleSystem* ps : systems) ps->update(dt);
            scene::FrameData frame;
            scene.fillFrame(frame, &cam, args.width, args.height);
            frame.effects.params = prm;
            frame.effects.params.shadowFilter = fuhgl::render::ShadowFilter::Pcss;
            frame.effects.applyTo(renderer);
            frame.view.env = &env;
            frame.view.fogColor = {0.66f, 0.74f, 0.84f};
            frame.view.fogDensity = 0.0008f;
            renderer.setFlowWater(&frame.flowWater);
            renderer.setInstanceBatches(&frame.instanceBatches);
            renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems, frame.lightProbes,
                            &frame.decals, frame.water, &frame.skins, &frame.subsurface);
            renderer.setFlowWater(nullptr);
        }
        fuhgl::gl::flush();
        renderer.output().bind();
        std::vector<unsigned char> pixels(static_cast<std::size_t>(args.width) * args.height * 4, 0);
        fuhgl::gl::readPixels(0, 0, args.width, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, pixels.data());
        const std::string path = args.prefix + "_" + sh.name + ".png";
        if (!screenshot::writePng(path.c_str(), pixels.data(), args.width, args.height)) {
            std::fprintf(stderr, "river: failed to write %s\n", path.c_str());
            ok = false;
            continue;
        }
        std::fprintf(stderr, "river: wrote %s (%dx%d, %d frames, GL %d.%d %s)\n", path.c_str(), args.width, args.height,
                     args.frames, fuhgl::gl::version().major, fuhgl::gl::version().minor,
                     fuhgl::gl::queryDeviceInfo().renderer.c_str());
    }
    return ok ? 0 : 1;
}
