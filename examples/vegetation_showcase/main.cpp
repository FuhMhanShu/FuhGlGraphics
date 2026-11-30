// G37 vegetation-showcase screenshot tool: the ecophysiological plant zoo (G37
// VegetationGenerator — life forms + species families + Space Colonization + climate-to-
// geometry rules + Da Vinci pipe model + baked leaf/bark tints) grown from different
// EcoEnvironments on a G24-noise terrain: trees (temperate round/oval, dense forest, boreal
// conifer, willow at the water, savanna umbrella, rainforest emergent, shore palm, autumn),
// multi-stem shrubs (temperate, dwarf conifer, thorn scrub, tropical, autumn) and carpets of
// the four grass kinds (alpine / meadow / dry / lush, instanced tufts).
// Leaves render through a separate MeshEntry with `subsurface` set, so the G33 SSS pass
// backlights the thin leaves. Noon sun with CSM shadows, sky cubemap + IBL, SSAO, TAA + ACES.
// Headless (surfaceless EGL) to PNG for docs/images/.
//
// Usage: fuhglgraphics_vegetation_showcase --prefix g37_vegetation [--width 1280]
//          [--height 720] [--frames 16] [--scale 1.0]
//
// Exit code 2 when no headless GL context is available.

#include <fuhglgraphics/graphics.hpp>

#include <fuhglgraphics/procedural/noise.hpp>
#include <fuhglgraphics/procedural/grass.hpp>
#include <fuhglgraphics/procedural/vegetation.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>

#include "../screenshot/png_writer.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

using fuhgl::math::Vec3;

struct Args {
    std::string prefix = "g37_vegetation";
    int width = 1280, height = 720, frames = 16;
    float scale = 1.f;
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--prefix") == 0 && i + 1 < argc) a.prefix = argv[++i];
        else if (std::strcmp(argv[i], "--width") == 0 && i + 1 < argc) a.width = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--height") == 0 && i + 1 < argc) a.height = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) a.frames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--scale") == 0 && i + 1 < argc) a.scale = std::atof(argv[++i]);
    }
    return a;
}

void aimAt(fuhgl::FirstPersonCamera& cam, const Vec3& target) {
    const Vec3 d = fuhgl::math::normalize(target - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);
}

float smoothstep01(float e0, float e1, float x) {
    const float t = std::min(1.f, std::max(0.f, (x - e0) / (e1 - e0)));
    return t * t * (3.f - 2.f * t);
}

Vec3 cubeDir(int face, int i, int j, int size) {
    const float u = 2.f * (static_cast<float>(i) + 0.5f) / static_cast<float>(size) - 1.f;
    const float v = 2.f * (static_cast<float>(j) + 0.5f) / static_cast<float>(size) - 1.f;
    Vec3 d;
    switch (face) {
        case 0: d = {1.f, -v, -u}; break;
        case 1: d = {-1.f, -v, u}; break;
        case 2: d = {u, 1.f, v}; break;
        case 3: d = {u, -1.f, -v}; break;
        case 4: d = {u, -v, 1.f}; break;
        default: d = {-u, -v, -1.f}; break;
    }
    return fuhgl::math::normalize(d);
}

// midday sky cubemap (G24 turbulence clouds)
fuhgl::Texture makeDaySky(int size, const fuhglgraphics::procedural::Noise& noise,
                          const Vec3& sunDir) {
    fuhgl::Texture cube;
    if (!cube.create(fuhgl::Texture::Target::Cube)) return cube;
    cube.bind();
    const fuhgl::Texture::CubeFace order[6] = {
        fuhgl::Texture::CubeFace::PosX, fuhgl::Texture::CubeFace::NegX, fuhgl::Texture::CubeFace::PosY,
        fuhgl::Texture::CubeFace::NegY, fuhgl::Texture::CubeFace::PosZ, fuhgl::Texture::CubeFace::NegZ,
    };
    const Vec3 zenith{0.10f, 0.32f, 0.78f}, horizon{0.66f, 0.78f, 0.95f};
    const Vec3 ground{0.42f, 0.44f, 0.40f}, sunTint{1.f, 0.95f, 0.8f};
    std::vector<unsigned char> px(static_cast<std::size_t>(size) * size * 4);
    for (int face = 0; face < 6; ++face) {
        for (int j = 0; j < size; ++j) {
            for (int i = 0; i < size; ++i) {
                const Vec3 dir = cubeDir(face, i, j, size);
                const float n = noise.turbulence3(dir.x * 3.4f + 2.2f, dir.y * 3.4f, dir.z * 3.4f + 6.1f, 5,
                                                  fuhglgraphics::procedural::Noise::Base::Simplex);
                const float cl = smoothstep01(0.42f, 0.75f, n + 0.12f * dir.y);
                Vec3 col = fuhgl::math::lerp(horizon, zenith, std::min(1.f, std::max(0.f, dir.y * 0.5f + 0.5f)));
                if (dir.y < 0.f) col = fuhgl::math::lerp(col, ground, std::min(1.f, -dir.y * 3.f));
                col = fuhgl::math::lerp(col, {1.f, 1.f, 1.f}, cl * 0.95f);
                const float sg = std::pow(std::max(fuhgl::math::dot(dir, sunDir), 0.f), 128.f);
                col += sunTint * sg * 2.6f;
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

bool renderToPng(fuhglgraphics::scene::Scene& scn, fuhgl::FirstPersonCamera& cam,
                 fuhglgraphics::render::DeferredRenderer& renderer, const fuhgl::render::Environment* env,
                 int frames, int width, int height, const std::string& outPath) {
    using namespace fuhglgraphics;
    for (int i = 0; i < frames; ++i) {
        scene::FrameData frame;
        scn.fillFrame(frame, &cam, width, height);
        frame.effects.applyTo(renderer);
        frame.view.env = env;
        frame.view.fogColor = {0.66f, 0.78f, 0.95f};
        frame.view.fogDensity = 0.0012f;
        renderer.setInstanceBatches(&frame.instanceBatches); // C2 culled instancing
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                        frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface);
    }
    fuhgl::gl::flush();
    renderer.output().bind();
    std::vector<unsigned char> pixels(static_cast<std::size_t>(width) * height * 4, 0);
    fuhgl::gl::readPixels(0, 0, width, height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE,
                          pixels.data());
    return fuhglgraphics::screenshot::writePng(outPath.c_str(), pixels.data(), width, height);
}

// one G37 plant: branch mesh + leaf mesh as two entries of one node (leaves get the G33 SSS
// subsurface factor from the material)
struct PlantActor {
    fuhgl::render::Mesh branches, leaves;
    float height = 0.f;
};

PlantActor buildPlant(const fuhglgraphics::procedural::EcoEnvironment& eco, unsigned seed,
                      float scale, const char* name,
                      fuhglgraphics::procedural::PlantHabit habit = fuhglgraphics::procedural::PlantHabit::Tree) {
    fuhglgraphics::procedural::VegetationGenerator gen;
    fuhglgraphics::procedural::VegetationParams p =
        fuhglgraphics::procedural::VegetationGenerator::randomParams(eco, seed, habit);
    p.scale *= scale;
    const fuhglgraphics::procedural::VegetationMesh vm = gen.generate(p);
    PlantActor a;
    a.height = vm.height;
    a.branches.setMeshData(vm.branches);
    a.leaves.setMeshData(vm.leaves);
    std::fprintf(stderr,
                 "vegetation_showcase: %-18s habit=%d crown=%d leaf=%d h=%.2f branches=%zu tris leaves=%zu tris\n",
                 name, static_cast<int>(vm.form.habit), static_cast<int>(vm.form.crown),
                 static_cast<int>(vm.form.leaf), vm.height, vm.branches.indices.size() / 3,
                 vm.leaves.indices.size() / 3);
    return a;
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
    if (!window.create("fuhglgraphics_vegetation_showcase", 64, 64)) {
        std::fprintf(stderr, "vegetation_showcase: no GL context (headless without EGL?)\n");
        return 2;
    }
    if (!fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "vegetation_showcase: context below GL 3.3\n");
        return 2;
    }

    const procedural::Noise noise(424242u);
    // low sun from -Z, slightly off-axis: the crowns are backlit -> G33 SSS glows through leaves
    const Vec3 sunDir = fuhgl::math::normalize(Vec3{0.30f, 0.42f, -0.85f});

    // --- terrain (G24 noise heightmap) ---
    scene::Scene scene;
    scene::Node& tn = scene.root().createChild("terrain");
    scene::TerrainComponent& tc = tn.attach<scene::TerrainComponent>();
    tc.levels = 4;
    tc.fovYDeg = 55.f;
    tc.albedo = {0.30f, 0.36f, 0.20f}; // grass
    tc.customDistances = {60.f, 150.f, 300.f};
    if (!tc.create(160, 160, 160.f, 160.f, 10.f)) {
        std::fprintf(stderr, "vegetation_showcase: terrain create failed\n");
        return 1;
    }
    for (int j = 0; j < tc.gridH; ++j)
        for (int i = 0; i < tc.gridW; ++i) {
            const float x = (static_cast<float>(i) / (tc.gridW - 1) - 0.5f) * tc.sizeX;
            const float z = (static_cast<float>(j) / (tc.gridH - 1) - 0.5f) * tc.sizeZ;
            float h = noise.height2(x * 0.02f, z * 0.02f, 5) * 0.35f;
            h *= smoothstep01(75.f, 40.f, std::hypot(x, z));
            tc.heights[static_cast<std::size_t>(j) * tc.gridW + i] = h;
        }
    tc.rebuildLod();

    // --- the G37 plant zoo: one EcoEnvironment per slot (same parameters as the G31 world's
    //     climate maps) -> life form + species family + crown + leaves. Back row: trees, front
    //     row: shrubs, carpets of the four grass kinds in between ---
    struct Slot {
        const char* name;
        float t, h, wind, density, season, water;
        unsigned seed;
        procedural::PlantHabit habit;
        float x, z;
    };
    using PH = procedural::PlantHabit;
    const Slot slots[] = {
        // trees (back row)
        {"temperate_round", 0.55f, 0.50f, 0.0f, 0.0f, 0.f, 0.f, 11u, PH::Tree, -36.f, -6.f},
        {"temperate_oval", 0.55f, 0.55f, 0.0f, 0.0f, 0.f, 0.f, 22u, PH::Tree, -27.f, -6.f},
        {"forest_dense", 0.60f, 0.55f, 0.1f, 0.95f, 0.f, 0.f, 33u, PH::Tree, -18.f, -6.f},
        {"boreal_conifer", 0.20f, 0.55f, 0.1f, 0.3f, 0.f, 0.f, 44u, PH::Tree, -9.f, -6.f},
        {"willow_water", 0.55f, 0.65f, 0.0f, 0.0f, 0.f, 1.f, 51u, PH::Tree, 0.f, -6.f},
        {"savanna_umbrella", 0.85f, 0.25f, 0.2f, 0.0f, 0.f, 0.f, 66u, PH::Tree, 9.f, -6.f},
        {"rainforest", 0.92f, 0.92f, 0.0f, 0.2f, 0.f, 0.f, 72u, PH::Tree, 18.f, -6.f},
        {"palm_shore", 0.92f, 0.85f, 0.3f, 0.0f, 0.f, 1.f, 85u, PH::Tree, 27.f, -6.f},
        {"autumn", 0.55f, 0.55f, 0.0f, 0.3f, 1.f, 0.f, 99u, PH::Tree, 36.f, -6.f},
        // shrubs (front row)
        {"shrub_temperate", 0.55f, 0.55f, 0.0f, 0.f, 0.f, 0.f, 201u, PH::Shrub, -24.f, 6.f},
        {"shrub_boreal", 0.20f, 0.50f, 0.2f, 0.f, 0.f, 0.f, 202u, PH::Shrub, -12.f, 6.f},
        {"shrub_dry_thorn", 0.85f, 0.15f, 0.2f, 0.f, 0.f, 0.f, 203u, PH::Shrub, 0.f, 6.f},
        {"shrub_tropical", 0.90f, 0.90f, 0.0f, 0.f, 0.f, 0.f, 204u, PH::Shrub, 12.f, 6.f},
        {"shrub_autumn", 0.55f, 0.50f, 0.0f, 0.f, 1.f, 0.f, 205u, PH::Shrub, 24.f, 6.f},
    };
    const int nSlots = static_cast<int>(sizeof(slots) / sizeof(slots[0]));
    std::vector<std::unique_ptr<PlantActor>> plants;
    for (int i = 0; i < nSlots; ++i) {
        procedural::EcoEnvironment eco;
        eco.temperature = slots[i].t;
        eco.humidity = slots[i].h;
        eco.windExposure = slots[i].wind;
        eco.windDir = {std::cos(0.6f), 0.f, std::sin(0.6f)}; // one prevailing wind for all
        eco.standDensity = slots[i].density;
        eco.season = slots[i].season;
        eco.waterProximity = slots[i].water;
        eco.seed = slots[i].seed;
        plants.push_back(std::make_unique<PlantActor>(
            buildPlant(eco, eco.seed, 1.0f, slots[i].name, slots[i].habit)));
        scene::Node& n = scene.root().createChild(std::string("plant_") + slots[i].name);
        n.translation = {slots[i].x, tc.heightAt(slots[i].x, slots[i].z), slots[i].z};
        scene::MeshEntry& be = n.attach<scene::MeshComponent>().addMesh(&plants.back()->branches);
        be.albedo = {1.f, 1.f, 1.f}; // vertex colors carry the baked bark tint
        be.roughness = 0.9f;
        be.subsurface = 0.f;
        scene::MeshEntry& le = n.attach<scene::MeshComponent>().addMesh(&plants.back()->leaves);
        le.albedo = {1.f, 1.f, 1.f};
        le.roughness = 0.75f;
        le.subsurface = 0.15f; // G33: backlit thin leaves glow (thickness rides in pbr.a)
        le.castShadow = true;
    }
    // grass carpets: one instanced tuft mesh per grass kind (meadow / lush / dry / alpine)
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> grassMeshes;
    {
        const procedural::GrassKind kinds[4] = {procedural::GrassKind::Alpine, procedural::GrassKind::Meadow,
                                                procedural::GrassKind::Dry, procedural::GrassKind::Lush};
        for (int k = 0; k < 4; ++k) {
            grassMeshes.push_back(std::make_unique<fuhgl::render::Mesh>());
            grassMeshes.back()->setMeshData(procedural::makeGrassTuft(kinds[k], 7u + k));
            scene::Node& gn = scene.root().createChild("grass" + std::to_string(k));
            gn.instancing.enabled = true;
            gn.instancing.culled = true; // C2: frustum-culled instance batch
            gn.instancing.layout = scene::InstanceLayout::Explicit;
            std::uint32_t hs = 1234u + static_cast<std::uint32_t>(k) * 77u;
            auto rnd = [&]() {
                hs = hs * 1664525u + 1013904223u;
                return static_cast<float>(hs >> 8) * (1.f / 16777216.f);
            };
            for (int i = 0; i < 2600; ++i) {
                const float x = -40.f + 20.f * k + rnd() * 20.f, z = -3.f + rnd() * 6.f;
                gn.instancing.transforms.push_back(fuhgl::math::translate({x, tc.heightAt(x, z) - 0.02f, z}) *
                                                   fuhgl::math::rotateY(rnd() * 6.283f) *
                                                   fuhgl::math::scale({0.9f + 0.4f * rnd(), 0.8f + 0.5f * rnd(), 1.f}));
            }
            scene::MeshEntry& ge = gn.attach<scene::MeshComponent>().addMesh(grassMeshes.back().get());
            ge.albedo = {1.f, 1.f, 1.f};
            ge.roughness = 0.9f;
            ge.castShadow = false;
        }
    }

    // --- sun + sky/IBL ---
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional(-sunDir, {1.0f, 0.93f, 0.80f}, 3.2f);

    fuhgl::Texture skyCube = makeDaySky(256, noise, sunDir);
    fuhgl::render::Environment env;
    if (skyCube.id() != 0 && !env.createFromCubemap(skyCube, 16, 32, 64))
        std::fprintf(stderr, "vegetation_showcase: IBL bake failed, continuing without env\n");
    env.intensity = 0.7f;

    fuhgl::FirstPersonCamera cam;
    cam.fovY = fuhgl::math::radians(55.f);
    scene.root().createChild("camera").attach<scene::CameraComponent>().camera = &cam;

    scene.root().effects.enable(render::Effect::Taa);
    scene.root().effects.enable(render::Effect::Upscale);
    scene.root().effects.enable(render::Effect::Tonemap);
    scene.root().effects.enable(render::Effect::Ibl);
    scene.root().effects.enable(render::Effect::CsmShadows);
    scene.root().effects.enable(render::Effect::Ssao);
    scene.root().effects.enable(render::Effect::Subsurface); // G33 backlighting through the leaves
    scene.root().effects.params.exposure = 1.0f;
    scene.root().effects.params.taaBlend = 0.08f;
    scene.root().effects.params.shadowCenter = {0.f, 6.f, 0.f};
    scene.root().effects.params.shadowRadius = 90.f;
    scene.root().effects.params.shadowZNear = 0.5f;
    scene.root().effects.params.shadowZFar = 260.f;
    scene.root().effects.params.ssaoRadius = 2.0f;
    scene.root().effects.params.ssaoIntensity = 1.0f;
    scene.root().effects.params.sssDistortion = 0.5f;
    scene.root().effects.params.sssPower = 2.5f;
    scene.root().effects.params.sssScale = 2.0f;
    scene.root().effects.params.sssThickness = 0.6f;

    render::DeferredRenderer renderer;
    if (!renderer.create(args.width, args.height, 0)) return 1;
    renderer.setRenderScale(args.scale);
    renderer.enableCsmShadows(1024, 4);
    if (skyCube.id() != 0) renderer.setSkyCubemap(&skyCube);
    renderer.skyTop = {0.10f, 0.32f, 0.78f};
    renderer.skyBottom = {0.66f, 0.78f, 0.95f};

    // shot 1: overview of the plant zoo (trees back, grass carpets, shrubs front)
    cam.position = {0.f, tc.heightAt(0.f, 34.f) + 11.f, 34.f};
    aimAt(cam, {0.f, tc.heightAt(0.f, 0.f) + 3.f, -2.f});
    const std::string widePath = args.prefix + "_wide.png";
    if (!renderToPng(scene, cam, renderer, &env, args.frames, args.width, args.height, widePath)) {
        std::fprintf(stderr, "vegetation_showcase: failed to write %s\n", widePath.c_str());
        return 1;
    }
    std::fprintf(stderr, "vegetation_showcase: wrote %s\n", widePath.c_str());

    // shot 2: closeup of the tropics (rainforest tree + palm + lush shrub + lush grass),
    // sun behind them (SSS through the big leaves)
    const float tx = slots[6].x + 4.5f;
    cam.position = {tx + 2.f, tc.heightAt(tx, 10.f) + 3.5f, 14.f};
    aimAt(cam, {tx, tc.heightAt(tx, -6.f) + plants[6]->height * 0.45f, -4.f});
    const std::string closePath = args.prefix + "_driptip_closeup.png";
    if (!renderToPng(scene, cam, renderer, &env, args.frames, args.width, args.height, closePath)) {
        std::fprintf(stderr, "vegetation_showcase: failed to write %s\n", closePath.c_str());
        return 1;
    }
    std::fprintf(stderr, "vegetation_showcase: wrote %s (GL %d.%d %s)\n", closePath.c_str(),
                 fuhgl::gl::version().major, fuhgl::gl::version().minor,
                 fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
