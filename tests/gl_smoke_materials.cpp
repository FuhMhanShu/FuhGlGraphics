// Headless smoke test (label "gl_context") for the Milestone B2 material blocks: two boxes
// share one preset material (one slot), a MaterialInstance turns the right box green while the
// left stays red (read back from the G-buffer albedo), the profiler counts the slots, and 300
// items with 60 materials render over several frames without GL errors. Skips (77) without GL.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/render/material_block.hpp>
#include <fuhglgraphics/render/render_graph_info.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

constexpr int kSkip = 77;

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_materials", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_materials: no GL context — SKIP\n");
        return false;
    }
    if (!fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "gl_smoke_materials: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

int failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "gl_smoke_materials: FAIL %s\n", what);
        ++failures;
    }
}

} // namespace

int main() {
    using namespace fuhglgraphics::render;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;
    const int W = 160, H = 90;
    DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    fuhgl::render::Mesh box;
    fuhgl::render::shapes::box(box, {0.6f, 0.6f, 0.6f}, {1.f, 1.f, 1.f});
    fuhgl::render::Material red = fuhgl::render::materials::pbr({0.9f, 0.05f, 0.05f}, 0.f, 0.6f);
    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 0.f, 4.f};
    fuhgl::render::SceneView scene;
    scene.camera = &cam;
    scene.width = W;
    scene.height = H;
    scene.aspect = static_cast<float>(W) / H;
    scene.items.push_back({&box, &red, fuhgl::math::translate({-1.f, 0.f, 0.f})});
    scene.items.push_back({&box, &red, fuhgl::math::translate({1.f, 0.f, 0.f})});
    scene.lights.push_back(fuhgl::render::Light::directional({0.f, 0.f, -1.f}, {1.f, 1.f, 1.f}, 2.f));

    auto albedoAt = [&](int x, int y) {
        std::vector<unsigned char> buf(static_cast<std::size_t>(W) * H * 4, 0);
        fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0);
        fuhgl::gl::functions().glBindTexture(fuhgl::gl::GL_TEXTURE_2D, renderer.texAlbedo().id());
        fuhgl::gl::getTexImage(fuhgl::gl::GL_TEXTURE_2D, 0, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, buf.data());
        const std::size_t c = (static_cast<std::size_t>(y) * W + static_cast<std::size_t>(x)) * 4;
        return std::array<int, 3>{buf[c], buf[c + 1], buf[c + 2]};
    };
    // box centres: x = +-1 at z = 0 seen from z = 4
    const int lx = W / 2 - static_cast<int>(W * 0.19f), rx = W / 2 + static_cast<int>(W * 0.19f), cy = H / 2;

    renderer.render(scene);
    const auto l0 = albedoAt(lx, cy), r0 = albedoAt(rx, cy);
    std::fprintf(stderr, "gl_smoke_materials: shared red: left (%d,%d,%d) right (%d,%d,%d), slots %u\n", l0[0], l0[1],
                 l0[2], r0[0], r0[1], r0[2], renderer.profiler().counters().materialSlots);
    expect(l0[0] > 150 && l0[1] < 60 && r0 == l0, "both boxes red");
    expect(renderer.profiler().counters().materialSlots == 2, "one shared slot + default");

    MaterialInstance green;
    green.setBaseColor(0.05f, 0.9f, 0.05f).setRoughness(0.2f);
    std::vector<const MaterialInstance*> inst = {nullptr, &green};
    renderer.setMaterialInstances(&inst);
    renderer.render(scene);
    const auto l1 = albedoAt(lx, cy), r1 = albedoAt(rx, cy);
    std::fprintf(stderr, "gl_smoke_materials: instance: left (%d,%d,%d) right (%d,%d,%d)\n", l1[0], l1[1], l1[2], r1[0],
                 r1[1], r1[2]);
    expect(l1 == l0, "left keeps the shared material");
    expect(r1[1] > 150 && r1[0] < 60, "right box green through the instance");
    expect(renderer.profiler().counters().materialSlots == 3, "instance adds one slot");
    renderer.setMaterialInstances(nullptr);
    renderer.render(scene);
    expect(albedoAt(rx, cy) == r0, "instance removed -> red again");

    // many materials over several frames (UBO growth, dedup per frame)
    std::vector<fuhgl::render::Material> mats;
    for (int i = 0; i < 60; ++i) mats.push_back(fuhgl::render::materials::pbr({i / 60.f, 0.3f, 1.f - i / 60.f}, 0.f, 0.5f));
    fuhgl::render::SceneView many = scene;
    many.items.clear();
    for (int i = 0; i < 300; ++i)
        many.items.push_back({&box, &mats[static_cast<std::size_t>(i % 60)],
                              fuhgl::math::translate({(i % 20) * 0.3f - 3.f, (i / 20) * 0.3f - 2.f, -3.f})});
    for (int f = 0; f < 3; ++f) renderer.render(many);
    expect(renderer.profiler().counters().materialSlots == 61, "60 materials + default");
    expect(fuhgl::gl::functions().glGetError() == 0, "no GL error");
    if (failures) return 1;
    std::fprintf(stderr, "gl_smoke_materials: PASS\n");
    return 0;
}
