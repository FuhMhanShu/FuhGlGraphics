// Builds every program of the deferred renderer on the driver at hand and draws one small picture with
// lamp shadows. Quick enough for the software OpenGL of the macOS CI runners, which take minutes for the
// larger smoke tests.
#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <cstdio>
#include <cstdlib>
#include <vector>

int main() {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#endif
    fuhgl::Window window;
    if (!window.create("gl_smoke_programs", 64, 64) || !fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_programs: no GL 3.3 context - SKIP\n");
        return 77;
    }
    constexpr int size = 64;
    fuhglgraphics::render::DeferredRenderer renderer;
    if (!renderer.create(size, size, 0)) {
        std::fprintf(stderr, "gl_smoke_programs: FAIL, the renderer cannot be created\n");
        return 1;
    }
    std::fprintf(stderr, "gl_smoke_programs: all programs built\n");

    // A lamp above a plate: the ground below it lies in the shadow.
    fuhgl::render::Mesh box, ground;
    fuhgl::render::shapes::box(box, {1.f, 0.1f, 1.f}, {0.9f, 0.9f, 0.9f});
    fuhgl::render::shapes::quad(ground, 8.f, {0.8f, 0.8f, 0.8f});
    fuhgl::render::Material material = fuhgl::render::materials::pbr({0.8f, 0.8f, 0.8f}, 0.f, 0.9f);
    fuhgl::FirstPersonCamera camera;
    camera.position = {0.f, 3.f, 7.f};
    camera.pitch = -0.4f;
    fuhgl::render::SceneView scene;
    scene.camera = &camera;
    scene.width = scene.height = size;
    scene.aspect = 1.f;
    scene.items.push_back({&ground, &material, fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f)});
    scene.items.push_back({&box, &material, fuhgl::math::translate({0.f, 1.f, 0.f})});
    auto lamp = fuhgl::render::Light::point({0.f, 2.5f, 0.f}, {1.f, 1.f, 1.f}, 8.f, 12.f);
    scene.lights.push_back(lamp);
    const auto picture = [&] {
        for (int i = 0; i < 3; ++i) renderer.render(scene);
        std::vector<unsigned char> all(std::size_t(size) * size * 4);
        renderer.output().bind();
        fuhgl::gl::functions().glReadPixels(0, 0, size, size, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, all.data());
        fuhgl::Framebuffer::unbind();
        return all;
    };
    picture(); // let the frame history settle
    const auto open = picture();
    renderer.enableLampShadows(2, 128);
    const auto shaded = picture();
    int darker = 0, brighter = 0;
    for (std::size_t i = 0; i < open.size(); i += 4) {
        darker += shaded[i] + 12 < open[i];
        brighter += shaded[i] > open[i] + 12;
    }
    std::fprintf(stderr, "gl_smoke_programs: lamp shadows=%d darker=%d brighter=%d of %d\n", renderer.activeLampShadows(), darker, brighter, size * size);
    if (renderer.activeLampShadows() != 1 || darker < 60 || brighter > darker / 4) { // a few edges still settle
        std::fprintf(stderr, "gl_smoke_programs: FAIL (lamp shadows)\n");
        return 1;
    }
    std::fprintf(stderr, "gl_smoke_programs: OK\n");
    return 0;
}
