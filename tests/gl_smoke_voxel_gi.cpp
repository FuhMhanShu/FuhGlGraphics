// Headless P7 smoke test (label "gl_context"): a sunlit red wall next to a white box whose
// face toward the wall lies in the sun's shadow. With Effect::VoxelGi (voxel cone tracing) on:
//   - the frame changes, and the change on the box is red-dominant (bounce off the red wall);
//   - the ground right under a low table gets darker (voxel occlusion of the sky light);
//   - switching the effect off reproduces the baseline frame exactly;
//   - no GL error is left over.
// Skips (77) without a GL 4.3 context.

#include <fuhglgraphics/graphics.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

constexpr int kSkip = 77;
constexpr int W = 256, H = 192;

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_voxel_gi", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_voxel_gi: no GL context — SKIP\n");
        return false;
    }
    if (!fuhgl::gl::version().atLeast(4, 3)) {
        std::fprintf(stderr, "gl_smoke_voxel_gi: context below GL 4.3 — SKIP\n");
        return false;
    }
    return true;
}

std::vector<unsigned char> renderFrame(fuhglgraphics::scene::Scene& scene, fuhgl::FirstPersonCamera& cam,
                                       fuhglgraphics::render::DeferredRenderer& renderer, bool gi) {
    using namespace fuhglgraphics;
    for (int i = 0; i < 4; ++i) { // a few frames: the bounce converges over frames
        scene::FrameData frame;
        scene.fillFrame(frame, &cam, W, H);
        frame.view.ambient = {0.25f, 0.28f, 0.34f};
        frame.effects.enable(render::Effect::Tonemap);
        frame.effects.enable(render::Effect::CsmShadows);
        if (gi) frame.effects.enable(render::Effect::VoxelGi);
        frame.effects.applyTo(renderer);
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                        frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface);
    }
    renderer.output().bind();
    std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4, 0);
    fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    fuhgl::gl::flush();
    return px;
}

// window position of a world point
bool project(const fuhgl::FirstPersonCamera& cam, const fuhgl::math::Vec3& p, int& x, int& y) {
    const fuhgl::math::Vec4 c = cam.viewProj(static_cast<float>(W) / H) * fuhgl::math::Vec4(p.x, p.y, p.z, 1.f);
    if (c.w <= 0.f) return false;
    x = static_cast<int>((c.x / c.w * 0.5f + 0.5f) * W);
    y = static_cast<int>((c.y / c.w * 0.5f + 0.5f) * H);
    return x >= 4 && y >= 4 && x < W - 4 && y < H - 4;
}

// mean rgb of a 7x7 window
void meanAt(const std::vector<unsigned char>& px, int x, int y, double out[3]) {
    out[0] = out[1] = out[2] = 0.0;
    for (int dy = -3; dy <= 3; ++dy)
        for (int dx = -3; dx <= 3; ++dx)
            for (int c = 0; c < 3; ++c) out[c] += px[(static_cast<std::size_t>(y + dy) * W + (x + dx)) * 4 + c] / 49.0;
}

} // namespace

int main() {
    using namespace fuhglgraphics;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    scene::Scene scene;
    fuhgl::render::Mesh ground, box, wall, top, leg;
    fuhgl::render::shapes::quad(ground, 20.f, {1, 1, 1});
    fuhgl::render::shapes::box(box, {0.5f, 0.5f, 0.5f}, {1, 1, 1});
    fuhgl::render::shapes::box(wall, {0.1f, 1.2f, 1.6f}, {1, 1, 1});
    fuhgl::render::shapes::box(top, {0.8f, 0.05f, 0.8f}, {1, 1, 1});
    fuhgl::render::shapes::box(leg, {0.05f, 0.2f, 0.05f}, {1, 1, 1});
    auto add = [&](fuhgl::render::Mesh* m, const fuhgl::math::Vec3& at, const fuhgl::math::Vec3& albedo) -> scene::MeshEntry& {
        scene::Node& n = scene.root().createChild("part");
        n.translation = at;
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(m);
        e.albedo = albedo;
        e.roughness = 0.9f;
        return e;
    };
    add(&ground, {0.f, 0.f, 0.f}, {0.5f, 0.5f, 0.5f}).localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    add(&wall, {-1.4f, 1.2f, 0.f}, {0.9f, 0.1f, 0.08f}); // red wall, its +x face is sunlit
    add(&box, {0.f, 0.5f, 0.f}, {0.85f, 0.85f, 0.85f});  // its -x face looks at the wall, away from the sun
    // a low table to the right: the ground under it sees little sky
    const fuhgl::math::Vec3 tc{2.2f, 0.f, 0.6f};
    add(&top, tc + fuhgl::math::Vec3{0.f, 0.42f, 0.f}, {0.6f, 0.6f, 0.6f});
    for (float sx : {-0.7f, 0.7f})
        for (float sz : {-0.7f, 0.7f}) add(&leg, tc + fuhgl::math::Vec3{sx, 0.2f, sz}, {0.6f, 0.6f, 0.6f});
    // sun from +x, steep enough that the table shadow covers the ground under it
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.75f, -0.6f, -0.2f}, {1.f, 0.95f, 0.9f}, 2.5f);

    fuhgl::FirstPersonCamera cam;
    cam.position = {-0.6f, 1.6f, 4.2f};
    cam.fovY = fuhgl::math::radians(60.f);
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(fuhgl::math::Vec3{0.6f, 0.4f, 0.f} - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);

    render::DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.enableCsmShadows(1024, 3);
    renderer.setEffectEnabled(render::Effect::Taa, false);
    renderer.voxelGi.resolution = 64;
    renderer.voxelGi.extent = 12.f;

    const auto base = renderFrame(scene, cam, renderer, false);
    const auto gi = renderFrame(scene, cam, renderer, true);
    const auto again = renderFrame(scene, cam, renderer, false);

    long diff = 0, redo = 0;
    for (std::size_t i = 0; i < base.size(); i += 4)
        for (int c = 0; c < 3; ++c) {
            diff += std::labs(static_cast<long>(gi[i + c]) - static_cast<long>(base[i + c]));
            redo += std::labs(static_cast<long>(again[i + c]) - static_cast<long>(base[i + c]));
        }
    int bx = 0, by = 0, ux = 0, uy = 0;
    const bool boxVisible = project(cam, {-0.52f, 0.5f, 0.15f}, bx, by);
    const bool underVisible = project(cam, tc + fuhgl::math::Vec3{0.f, 0.01f, 0.f}, ux, uy);
    double b0[3] = {}, b1[3] = {}, u0[3] = {}, u1[3] = {};
    if (boxVisible) {
        meanAt(base, bx, by, b0);
        meanAt(gi, bx, by, b1);
    }
    if (underVisible) {
        meanAt(base, ux, uy, u0);
        meanAt(gi, ux, uy, u1);
    }
    std::fprintf(stderr,
                 "gl_smoke_voxel_gi: |diff| %ld redo %ld box face (%d,%d) %.1f/%.1f/%.1f -> %.1f/%.1f/%.1f, "
                 "under table (%d,%d) %.1f -> %.1f\n",
                 diff, redo, bx, by, b0[0], b0[1], b0[2], b1[0], b1[1], b1[2], ux, uy, u0[0] + u0[1] + u0[2],
                 u1[0] + u1[1] + u1[2]);
    bool ok = true;
    if (diff < 3000) {
        std::fprintf(stderr, "gl_smoke_voxel_gi: VoxelGi did not change the frame\n");
        ok = false;
    }
    if (!boxVisible || (b1[0] - b0[0]) <= 1.0 || (b1[0] - b0[0]) < 1.5 * (b1[1] - b0[1])) {
        std::fprintf(stderr, "gl_smoke_voxel_gi: no red bounce on the box face\n");
        ok = false;
    }
    if (!underVisible || u1[0] + u1[1] + u1[2] >= u0[0] + u0[1] + u0[2]) {
        std::fprintf(stderr, "gl_smoke_voxel_gi: no occlusion under the table\n");
        ok = false;
    }
    if (redo != 0) {
        std::fprintf(stderr, "gl_smoke_voxel_gi: effect off again differs from the baseline\n");
        ok = false;
    }
    if (fuhgl::gl::lastError() != fuhgl::gl::Error::NoError) {
        std::fprintf(stderr, "gl_smoke_voxel_gi: GL error left over\n");
        ok = false;
    }
    if (!ok) return 1;
    std::fprintf(stderr, "gl_smoke_voxel_gi: OK (GL %d.%d %s)\n", fuhgl::gl::version().major, fuhgl::gl::version().minor,
                 fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
