// P6 screenshot tool: two procedural humans with strand hair and simulated garments (a tunic
// skirt and a cloak, draped by anim::ClothSim against the skin SDF), rendered with the P6
// effects off and on (Effect::HairShading, Effect::ClothShading) as a side-by-side compare.
//   fuhglgraphics_character_cloth_screenshot [--prefix p6_character] [--width 960] [--height 720]
//       [--frames 8] [--res 72] [--wind 1]

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/procedural/garment.hpp>
#include <fuhglgraphics/procedural/hairgen.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>

#include "../screenshot/png_writer.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

struct Args {
    std::string prefix = "p6_character";
    int width = 960, height = 720, frames = 8, res = 72;
    float wind = 1.f;
    float backlit = -1.f, rough = -1.f, spec = -1.f, scatter = -1.f;
    int fibers = -1;
    bool closeup = false;
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--prefix") == 0 && i + 1 < argc) a.prefix = argv[++i];
        else if (std::strcmp(argv[i], "--width") == 0 && i + 1 < argc) a.width = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--height") == 0 && i + 1 < argc) a.height = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) a.frames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--res") == 0 && i + 1 < argc) a.res = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--backlit") == 0 && i + 1 < argc) a.backlit = static_cast<float>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--hair-roughness") == 0 && i + 1 < argc) a.rough = static_cast<float>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--hair-specular") == 0 && i + 1 < argc) a.spec = static_cast<float>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--hair-scatter") == 0 && i + 1 < argc) a.scatter = static_cast<float>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--fibers") == 0 && i + 1 < argc) a.fibers = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--closeup") == 0) a.closeup = true;
        else if (std::strcmp(argv[i], "--wind") == 0 && i + 1 < argc) a.wind = static_cast<float>(std::atof(argv[++i]));
    }
    return a;
}

namespace pg = fuhglgraphics::procedural;

/// One dressed character: body + hair mesh, garments with their own cloth state.
struct Character {
    pg::Skeleton skel;
    pg::Anatomy an;
    std::unique_ptr<pg::AnatomyField> field;
    fuhgl::render::Mesh body;
    std::vector<pg::Garment> garments;
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> garmentMeshes;
};

bool build(Character& ch, bool male, float age, unsigned seed, int res, const std::vector<pg::GarmentParams>& clothes) {
    pg::HumanTraits t;
    t.sex = male ? pg::Sex::Male : pg::Sex::Female;
    t.ageYears = age;
    t.hairTone = male ? 0.35f : 0.72f;
    pg::HumanBlueprint bp = pg::deriveHumanBlueprint(t, seed);
    bp.strandHair = true;
    if (!male) bp.hair = pg::HairStyle::Long;
    ch.skel = pg::buildHumanSkeleton(bp);
    ch.an = pg::deriveHumanAnatomy(bp);
    const pg::HumanLook look = pg::deriveHumanLook(t, seed);
    pg::SurfaceMasks surf = pg::extractSurface(ch.skel, ch.an, res, fuhgl::math::Vec3{1.f, 1.f, 1.f});
    pg::paintHuman(surf, ch.skel, bp, look, ch.an);
    pg::appendMesh(surf.mesh, pg::generateHair(ch.skel, bp, look, ch.an, {}, seed));
    if (!ch.body.create()) return false;
    ch.body.setMeshData(surf.mesh);
    ch.field = std::make_unique<pg::AnatomyField>(ch.skel, ch.an);
    for (const pg::GarmentParams& gp : clothes) {
        const auto t0 = std::chrono::steady_clock::now();
        ch.garments.push_back(pg::generateGarment(ch.skel, bp, *ch.field, gp));
        const pg::Garment& g = ch.garments.back();
        std::fprintf(stderr, "character_cloth: garment %d x %d particles, draped in %.0f ms, stretch %.3f, penetration %.4f m\n",
                     g.sim.rows(), g.sim.cols(),
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(),
                     g.sim.maxStretch(), g.sim.maxPenetration());
        auto m = std::make_unique<fuhgl::render::Mesh>();
        if (!m->create()) return false;
        m->setMeshData(g.mesh, fuhgl::Buffer::Usage::DynamicDraw);
        ch.garmentMeshes.push_back(std::move(m));
    }
    return true;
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
    if (!window.create("fuhglgraphics_character_cloth_screenshot", 64, 64) || !fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "character_cloth_screenshot: no GL 3.3 context\n");
        return 2;
    }
    render::DeferredRenderer renderer;
    const int halfW = args.width / 2;
    if (!renderer.create(halfW, args.height, 0)) return 1;
    renderer.skyTop = {0.30f, 0.45f, 0.70f};
    renderer.skyBottom = {0.80f, 0.80f, 0.78f};
    if (args.backlit >= 0.f) renderer.hairShading.backlit = args.backlit;
    if (args.rough >= 0.f) renderer.hairShading.roughness = args.rough;
    if (args.spec >= 0.f) renderer.hairShading.specular = args.spec;
    if (args.scatter >= 0.f) renderer.hairShading.scatter = args.scatter;
    if (args.fibers >= 0) renderer.hairShading.fibers = args.fibers;

    // garments: tunic skirt (wool) for the man, cloak (green felt) for the woman
    pg::GarmentParams tunic;
    tunic.kind = pg::GarmentKind::Skirt;
    tunic.color = {0.52f, 0.38f, 0.24f};
    tunic.lining = {0.40f, 0.31f, 0.22f};
    tunic.cloth.bend = 0.25f;
    pg::GarmentParams cloak;
    cloak.kind = pg::GarmentKind::Cloak;
    cloak.color = {0.18f, 0.27f, 0.16f};
    cloak.lining = {0.45f, 0.36f, 0.25f};
    cloak.cloth.bend = 0.1f;
    Character man, woman;
    if (!build(man, true, 34.f, 5u, args.res, {tunic}) || !build(woman, false, 27.f, 11u, args.res, {cloak})) return 1;
    for (Character* ch : {&man, &woman})
        for (pg::Garment& g : ch->garments) g.sim.params.wind = fuhgl::math::Vec3{1.2f, 0.f, 0.6f} * args.wind;

    scene::Scene scene;
    fuhgl::render::Mesh ground;
    fuhgl::render::shapes::quad(ground, 60.f, {1, 1, 1});
    scene::MeshEntry& ge = scene.root().createChild("ground").attach<scene::MeshComponent>().addMesh(&ground);
    ge.albedo = {0.36f, 0.34f, 0.27f};
    ge.roughness = 0.95f;
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    // low sun from the side and behind: backlit hair (TT) and grazing light on the fabric
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({0.75f, -0.45f, 0.5f}, {1.f, 0.88f, 0.72f}, 3.4f);
    scene.root().createChild("fill").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.5f, -0.3f, -0.8f}, {0.55f, 0.65f, 0.85f}, 0.9f);
    auto place = [&](Character& ch, const char* name, float x, float rotY) {
        scene::Node& n = scene.root().createChild(name);
        n.translation = {x, 0.f, 0.f};
        n.rotation = fuhgl::math::fromAxisAngle(rotY, {0.f, 1.f, 0.f});
        scene::MeshComponent& mc = n.attach<scene::MeshComponent>();
        scene::MeshEntry& be = mc.addMesh(&ch.body);
        be.roughness = 0.55f;
        be.subsurface = 0.35f;
        for (auto& m : ch.garmentMeshes) {
            scene::MeshEntry& e = mc.addMesh(m.get());
            e.roughness = 0.85f;
        }
    };
    place(man, "man", -0.45f, 0.35f);
    place(woman, "woman", 0.5f, -2.6f); // turned away: the cloak and the long hair face the camera

    fuhgl::FirstPersonCamera cam;
    cam.fovY = fuhgl::math::radians(38.f);
    cam.farPlane = 200.f;
    cam.position = {0.f, 1.12f, 4.2f};
    cam.pitch = -0.04f;
    if (args.closeup) { // the woman's head and shoulders
        cam.position = {0.5f, 1.5f, 1.2f};
        cam.pitch = -0.05f;
    }

    // a few seconds of wind on the garments before the shots
    for (int i = 0; i < 90; ++i)
        for (Character* ch : {&man, &woman})
            for (std::size_t k = 0; k < ch->garments.size(); ++k) ch->garments[k].update(1.f / 60.f);
    for (Character* ch : {&man, &woman})
        for (std::size_t k = 0; k < ch->garments.size(); ++k)
            ch->garmentMeshes[k]->setMeshData(ch->garments[k].mesh, fuhgl::Buffer::Usage::DynamicDraw);

    auto shot = [&](bool p6, std::vector<unsigned char>& px) {
        for (int i = 0; i < args.frames; ++i) {
            scene::FrameData frame;
            scene.fillFrame(frame, &cam, halfW, args.height);
            frame.effects.enable(render::Effect::Tonemap);
            frame.effects.enable(render::Effect::Taa);
            frame.effects.enable(render::Effect::CsmShadows);
            frame.effects.enable(render::Effect::Hbao);
            frame.effects.enable(render::Effect::Subsurface);
            if (p6) {
                frame.effects.enable(render::Effect::HairShading);
                frame.effects.enable(render::Effect::ClothShading);
            }
            frame.effects.params.tonemapOperator = static_cast<int>(render::TonemapOperator::Agx);
            frame.effects.applyTo(renderer);
            renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                            frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface);
        }
        renderer.output().bind();
        px.assign(static_cast<std::size_t>(halfW) * args.height * 4, 0);
        fuhgl::gl::readPixels(0, 0, halfW, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        fuhgl::Framebuffer::unbind();
    };
    std::vector<unsigned char> off, on;
    shot(false, off);
    shot(true, on);
    std::vector<unsigned char> cmp(static_cast<std::size_t>(halfW) * 2 * args.height * 4);
    for (int y = 0; y < args.height; ++y) {
        std::memcpy(&cmp[(static_cast<std::size_t>(y) * halfW * 2) * 4], &off[static_cast<std::size_t>(y) * halfW * 4],
                    static_cast<std::size_t>(halfW) * 4);
        std::memcpy(&cmp[(static_cast<std::size_t>(y) * halfW * 2 + halfW) * 4], &on[static_cast<std::size_t>(y) * halfW * 4],
                    static_cast<std::size_t>(halfW) * 4);
    }
    const std::string path = args.prefix + "_compare.png";
    const bool ok = screenshot::writePng(path.c_str(), cmp.data(), halfW * 2, args.height);
    std::fprintf(stderr, "character_cloth_screenshot: %s %s\n", ok ? "wrote" : "FAILED", path.c_str());
    return ok ? 0 : 1;
}
