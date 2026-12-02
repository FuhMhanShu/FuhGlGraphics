// Headless 12d smoke test (label "gl_context"): a ground plane opts into the
// live simulation field tint (MeshEntry::simTint, DeferredRenderer::setSimFields).
// The scene renders once with the pristine atlas and once after the simulation
// burnt + dried the centre — the tinted frame must be measurably darker there
// (the atlas is live, not a once-per-shot bake) and no GL error may be left
// over. Skips cleanly with exit code 77 without GL >= 3.3.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/gpu/sim_fields.hpp>
#include <fuhglgraphics/world/simulation.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

constexpr int kSkip = 77;
constexpr int W = 256, H = 256;

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_sim_fields", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_sim_fields: no GL context — SKIP\n");
        return false;
    }
    if (!fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "gl_smoke_sim_fields: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

std::vector<unsigned char> renderFrame(fuhglgraphics::scene::Scene& scene, fuhgl::FirstPersonCamera& cam,
                                       fuhglgraphics::render::DeferredRenderer& renderer,
                                       fuhglgraphics::gpu::SimFieldTexture* sim) {
    using namespace fuhglgraphics;
    renderer.setSimFields(sim);
    for (int i = 0; i < 3; ++i) {
        scene::FrameData frame;
        scene.fillFrame(frame, &cam, W, H);
        frame.effects.enable(render::Effect::Tonemap);
        frame.effects.applyTo(renderer);
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                        frame.lightProbes, &frame.decals, frame.water, &frame.skins,
                        &frame.subsurface, frame.weather, &frame.simTint);
    }
    renderer.output().bind();
    std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4, 0);
    fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    fuhgl::gl::flush();
    return px;
}

long centerLuma(const std::vector<unsigned char>& px) {
    long sum = 0;
    for (int y = H / 3; y < 2 * H / 3; ++y)
        for (int x = W / 3; x < 2 * W / 3; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * W + x) * 4;
            sum += px[i] + px[i + 1] + px[i + 2];
        }
    return sum;
}

} // namespace

int main() {
    using namespace fuhglgraphics;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    // a flat 8x8 cell grid (cellSize 2 m -> 16 m extent) centred on the origin;
    // the ground quad spans the same rectangle. Moisture 0.1 (dry) so the centre
    // cell carries ignitable fuel (ignitionMoisture 0.45) and shows the drought tint
    world::WorldSimulation sim;
    sim.initUniform(8, 8, 2.f, 0.1f, 0.8f);
    gpu::SimFieldTexture simTex;
    if (!simTex.create(sim)) {
        std::fprintf(stderr, "gl_smoke_sim_fields: atlas creation failed\n");
        return 1;
    }

    scene::Scene scene;
    fuhgl::render::Mesh ground;
    fuhgl::render::shapes::quad(ground, 16.f, {0.35f, 0.55f, 0.3f}); // green ground
    scene::Node& gn = scene.root().createChild("ground");
    scene::MeshEntry& ge = gn.attach<scene::MeshComponent>().addMesh(&ground);
    ge.albedo = {0.35f, 0.55f, 0.3f};
    ge.roughness = 1.f;
    ge.castShadow = false;
    ge.materialId = 1;
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f); // XY quad -> world XZ
    ge.simTint = true; // 12d: the live atlas tints this item in the G-buffer pass
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.4f, -0.8f, -0.3f}, {1.f, 0.95f, 0.85f}, 2.5f);

    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 6.f, 10.f};
    cam.fovY = fuhgl::math::radians(50.f);
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(fuhgl::math::Vec3{0.f, 0.f, 0.f} - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);

    render::DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.setEffectEnabled(render::Effect::Taa, false);

    // baseline: the live atlas is attached, the simulation state is still pristine
    const auto pristine = renderFrame(scene, cam, renderer, &simTex);

    // burn + dry the centre: char + drought change the fields -> the atlas -> the frame
    if (!sim.ignite(0.f, 0.f)) {
        std::fprintf(stderr, "gl_smoke_sim_fields: the centre cell carries no dry fuel\n");
        return 1;
    }
    world::SimInputs in;
    in.sun = 0.f;
    in.windSpeed = 0.f;
    for (int i = 0; i < 60; ++i) sim.step(in, 1.f);
    if (!simTex.update(sim)) {
        std::fprintf(stderr, "gl_smoke_sim_fields: atlas update failed\n");
        return 1;
    }
    const auto burnt = renderFrame(scene, cam, renderer, &simTex);

    // the atlas was really re-uploaded (live, not a once-per-shot bake)
    if (simTex.uploads() < 2) {
        std::fprintf(stderr, "gl_smoke_sim_fields: no re-upload after the sim advanced\n");
        return 1;
    }

    const long lumaPristine = centerLuma(pristine);
    const long lumaBurnt = centerLuma(burnt);
    std::fprintf(stderr, "gl_smoke_sim_fields: pristine=%ld burnt=%ld uploads=%llu bytes=%llu\n",
                 lumaPristine, lumaBurnt, (unsigned long long)simTex.uploads(),
                 (unsigned long long)simTex.uploadBytes());
    if (lumaBurnt >= lumaPristine) {
        std::fprintf(stderr, "gl_smoke_sim_fields: the burnt state did not darken the ground\n");
        return 1;
    }
    if (fuhgl::gl::functions().glGetError() != 0) {
        std::fprintf(stderr, "gl_smoke_sim_fields: GL error left over\n");
        return 1;
    }
    std::fprintf(stderr, "gl_smoke_sim_fields: ok\n");
    return 0;
}
