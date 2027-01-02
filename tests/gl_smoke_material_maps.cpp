// Headless smoke test (label "gl_context") of the maps of imported models: Material::surfaceMap
// (R occlusion, G roughness, B metallic), emissiveMap and alphaCutoff. Reads the G-buffer back.
// Also checks that the next item without maps keeps its own values. Skips (77) without GL.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>
#include <fuhgl/render/procedural.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
constexpr int kSkip = 77, W = 128, H = 64;
int failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "gl_smoke_material_maps: FAIL %s\n", what); ++failures; }
}
fuhgl::Texture flat(unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    fuhgl::render::procedural::Image image;
    image.width = image.height = 4;
    for (int i = 0; i < 16; ++i) image.rgba.insert(image.rgba.end(), {r, g, b, a});
    return fuhgl::render::procedural::makeTexture(image, true);
}
struct Pixel { float v[4]; };
/// Byte targets are read as bytes: WebGL 2 has no float readback for them.
Pixel at(const fuhgl::Texture& texture, int x, bool hdr = false) {
    const std::size_t from = (static_cast<std::size_t>(H / 2) * W + static_cast<std::size_t>(x)) * 4, size = static_cast<std::size_t>(W) * H * 4;
    Pixel result{};
    if (hdr) {
        std::vector<float> all(size, 0.f);
        fuhglgraphics::test::readTexture(texture, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_FLOAT, all.data());
        for (std::size_t i = 0; i < 4; ++i) result.v[i] = all[from + i];
    } else {
        std::vector<unsigned char> all(size, 0);
        fuhglgraphics::test::readTexture(texture, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, all.data());
        for (std::size_t i = 0; i < 4; ++i) result.v[i] = static_cast<float>(all[from + i]) / 255.f;
    }
    return result;
}
bool near(float a, float b) { return std::fabs(a - b) < 0.02f; }
} // namespace

int main() {
    using namespace fuhglgraphics;
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("gl_smoke_material_maps", 64, 64) || !test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_material_maps: no usable GL context — SKIP\n");
        return kSkip;
    }
    const fuhgl::Texture surface = flat(64, 128, 0, 255), glow = flat(0, 255, 0, 255), half = flat(255, 255, 255, 100);
    fuhgl::render::Mesh box;
    fuhgl::render::shapes::box(box, {1.f, 1.f, 1.f}, {1.f, 1.f, 1.f});
    fuhgl::render::Material mapped = fuhgl::render::materials::pbr({0.8f, 0.8f, 0.8f}, 1.f, 1.f),
                           plain = fuhgl::render::materials::pbr({0.8f, 0.8f, 0.8f}, 1.f, 1.f);
    mapped.surfaceMap = &surface;
    mapped.emissiveMap = &glow;
    mapped.emissive = {2.f, 2.f, 2.f};

    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 0.f, 4.f};
    fuhgl::render::SceneView scene;
    scene.camera = &cam;
    scene.width = W;
    scene.height = H;
    scene.aspect = static_cast<float>(W) / H;
    scene.items.push_back({&box, &mapped, fuhgl::math::translate({-1.3f, 0.f, 0.f})});
    scene.items.push_back({&box, &plain, fuhgl::math::translate({1.3f, 0.f, 0.f})});
    scene.lights.push_back(fuhgl::render::Light::directional({0.f, 0.f, -1.f}, {1.f, 1.f, 1.f}, 1.f));

    const int left = W / 2 - 20, right = W / 2 + 20;
    for (const bool permutations : {false, true}) {
        render::DeferredRenderer renderer;
        if (!renderer.create(W, H, 0)) return 1;
        renderer.setEffectEnabled(render::Effect::Taa, false);
        renderer.materialPermutations = permutations;
        plain.albedoTexture = nullptr;
        plain.alphaCutoff = 0.f;
        renderer.render(scene);
        Pixel pbr = at(renderer.texPbr(), left), emissive = at(renderer.texEmissive(), left, true);
        expect(near(pbr.v[0], 0.f) && near(pbr.v[1], 0.5f) && near(pbr.v[2], 0.25f), "surface map: metallic, roughness, occlusion");
        expect(near(emissive.v[0], 0.f) && near(emissive.v[1], 2.f) && near(emissive.v[2], 0.f), "emissive map colours the emission");
        pbr = at(renderer.texPbr(), right);
        emissive = at(renderer.texEmissive(), right, true);
        expect(near(pbr.v[0], 1.f) && near(pbr.v[1], 1.f) && near(pbr.v[2], 1.f) && near(emissive.v[1], 0.f), "plain neighbour keeps its factors");
        plain.albedoTexture = &half; // alpha 100/255 = 0.39
        plain.alphaCutoff = 0.3f;
        renderer.render(scene);
        expect(!near(at(renderer.texAlbedo(), right).v[0], at(renderer.texAlbedo(), W / 2).v[0]), "alpha above the cutoff stays");
        plain.alphaCutoff = 0.5f;
        renderer.render(scene);
        expect(near(at(renderer.texAlbedo(), right).v[0], at(renderer.texAlbedo(), W / 2).v[0]), "alpha below the cutoff is cut out"); // like the gap
        expect(at(renderer.texAlbedo(), left).v[0] > 0.3f, "the cut-out stays with its material");
    }
    expect(fuhgl::gl::lastError() == fuhgl::gl::Error::NoError, "no GL error");
    if (failures) return 1;
    std::fprintf(stderr, "gl_smoke_material_maps: OK\n");
    return 0;
}
