// Headless smoke test (label "gl_context") for the rendering 2.0 lighting terms
// (DeferredRenderer::LightingParams): each term is switched on/off on the same scene and its
// effect is read back — sRGB albedo decode (G-buffer albedo), geometric specular AA
// (G-buffer roughness on a high-frequency corrugated surface), multiple-scattering energy
// compensation (rough metal brighter) and the hemisphere ambient (sky-facing surfaces
// brighter than ground-facing ones without IBL). Skips (77) without a GL >= 3.3 context.

#include <fuhglgraphics/graphics.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

constexpr int kSkip = 77;
int failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "gl_smoke_lighting: FAIL %s\n", what);
        ++failures;
    }
}

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_lighting", 64, 64) || !fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "gl_smoke_lighting: no GL >= 3.3 context — SKIP\n");
        return false;
    }
    return true;
}

/// corrugated plane: normals swing +-60 deg every few cm (sub-pixel from far away)
fuhgl::render::MeshData corrugated(int n, float size) {
    fuhgl::render::MeshData md;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            const float x = (static_cast<float>(i) / n - 0.5f) * size;
            const float z = (static_cast<float>(j) / n - 0.5f) * size;
            const float s = std::sin(static_cast<float>(i) * 2.1f) * 1.7f;
            const float t = std::cos(static_cast<float>(j) * 1.9f) * 1.7f;
            const fuhgl::math::Vec3 nn = fuhgl::math::normalize({s, 1.f, t});
            const float v[11] = {x, 0.f, z, nn.x, nn.y, nn.z, 1.f, 1.f, 1.f,
                                 static_cast<float>(i) / n, static_cast<float>(j) / n};
            md.vertices.insert(md.vertices.end(), v, v + 11);
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const unsigned a = static_cast<unsigned>(i + (n + 1) * j), b = a + 1, c = a + static_cast<unsigned>(n + 1), d = c + 1;
            md.indices.insert(md.indices.end(), {a, c, b, b, c, d});
        }
    return md;
}

} // namespace

int main() {
    using namespace fuhglgraphics::render;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;
    const int W = 160, H = 90;
    DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;

    auto readTex = [&](const fuhgl::Texture& t, int x, int y) {
        std::vector<unsigned char> buf(static_cast<std::size_t>(W) * H * 4, 0);
        fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0);
        fuhgl::gl::functions().glBindTexture(fuhgl::gl::GL_TEXTURE_2D, t.id());
        fuhgl::gl::getTexImage(fuhgl::gl::GL_TEXTURE_2D, 0, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, buf.data());
        const std::size_t c = (static_cast<std::size_t>(y) * W + static_cast<std::size_t>(x)) * 4;
        return std::array<int, 4>{buf[c], buf[c + 1], buf[c + 2], buf[c + 3]};
    };
    auto readOut = [&](int x, int y) {
        renderer.output().bind();
        unsigned char px[4] = {0, 0, 0, 0};
        fuhgl::gl::readPixels(x, y, 1, 1, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px);
        fuhgl::Framebuffer::unbind();
        return static_cast<int>(px[0]) + px[1] + px[2];
    };

    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 0.f, 3.f};
    fuhgl::render::SceneView scene;
    scene.camera = &cam;
    scene.width = W;
    scene.height = H;
    scene.aspect = static_cast<float>(W) / H;
    fuhgl::render::Mesh box;
    fuhgl::render::shapes::box(box, {0.8f, 0.8f, 0.8f}, {1.f, 1.f, 1.f});
    const int cx = W / 2, cy = H / 2;

    // --- sRGB albedo decode: mid grey 0.5 -> ~0.22 linear in the G-buffer --------------------
    fuhgl::render::Material grey = fuhgl::render::materials::pbr({0.5f, 0.5f, 0.5f}, 0.f, 0.6f);
    scene.items = {{&box, &grey, fuhgl::math::Mat4{}}};
    scene.lights = {fuhgl::render::Light::directional({0.f, 0.f, -1.f}, {1.f, 1.f, 1.f}, 1.f)};
    renderer.lighting.srgbAlbedo = false;
    renderer.render(scene);
    const int linear = readTex(renderer.texAlbedo(), cx, cy)[0];
    renderer.lighting.srgbAlbedo = true;
    renderer.render(scene);
    const int decoded = readTex(renderer.texAlbedo(), cx, cy)[0];
    std::fprintf(stderr, "gl_smoke_lighting: albedo 0.5 -> %d (off) / %d (sRGB decode)\n", linear, decoded);
    expect(std::abs(linear - 128) <= 2, "albedo stored as authored without decode");
    expect(std::abs(decoded - 56) <= 3, "albedo decoded to ~0.22");

    // --- geometric specular AA: high-frequency normals widen the stored roughness ------------
    fuhgl::render::Mesh plate;
    plate.setMeshData(corrugated(400, 40.f));
    fuhgl::render::Material glossy = fuhgl::render::materials::pbr({0.8f, 0.8f, 0.8f}, 0.f, 0.15f);
    scene.items = {{&plate, &glossy, fuhgl::math::translate({0.f, -1.5f, -8.f})}};
    cam.pitch = -0.2f;
    renderer.lighting.specularAA = false;
    renderer.render(scene);
    const int r0 = readTex(renderer.texPbr(), cx, cy / 2)[1];
    renderer.lighting.specularAA = true;
    renderer.render(scene);
    const int r1 = readTex(renderer.texPbr(), cx, cy / 2)[1];
    std::fprintf(stderr, "gl_smoke_lighting: roughness on corrugated plate %d (off) / %d (spec AA)\n", r0, r1);
    expect(std::abs(r0 - 38) <= 2, "roughness unchanged without spec AA");
    expect(r1 > r0 + 30, "spec AA widens the roughness of sub-pixel normal detail");
    cam.pitch = 0.f;

    // --- multiple scattering: a rough metal gets its lost specular energy back ---------------
    fuhgl::render::Material roughMetal = fuhgl::render::materials::pbr({0.95f, 0.95f, 0.95f}, 1.f, 0.9f);
    scene.items = {{&box, &roughMetal, fuhgl::math::Mat4{}}};
    scene.lights = {fuhgl::render::Light::directional(fuhgl::math::normalize({0.3f, -0.3f, -1.f}), {1.f, 1.f, 1.f}, 0.6f)};
    scene.ambient = {0.f, 0.f, 0.f};
    renderer.lighting.multiScatter = false;
    renderer.render(scene);
    const int ms0 = readOut(cx, cy);
    renderer.lighting.multiScatter = true;
    renderer.render(scene);
    const int ms1 = readOut(cx, cy);
    std::fprintf(stderr, "gl_smoke_lighting: rough metal %d (single scatter) / %d (multi scatter)\n", ms0, ms1);
    expect(ms1 > ms0 + 6, "multi-scatter compensation brightens rough metal");

    // --- hemisphere ambient: faces toward the sky brighter than faces toward the ground ----
    // (flat ambient: the same; mean brightness preserved). Top face seen from above vs bottom
    // face seen from below, no lights, no IBL.
    scene.lights.clear();
    scene.ambient = {0.4f, 0.4f, 0.45f};
    scene.items = {{&box, &grey, fuhgl::math::Mat4{}}};
    auto topBottom = [&](int& top, int& bottom) {
        cam.position = {0.f, 3.f, 0.01f};
        cam.pitch = -1.55f;
        renderer.render(scene);
        top = readOut(cx, cy);
        cam.position = {0.f, -3.f, 0.01f};
        cam.pitch = 1.55f;
        renderer.render(scene);
        bottom = readOut(cx, cy);
    };
    int t0 = 0, b0 = 0, t1 = 0, b1 = 0;
    renderer.lighting.hemisphereAmbient = false;
    topBottom(t0, b0);
    renderer.lighting.hemisphereAmbient = true;
    topBottom(t1, b1);
    std::fprintf(stderr, "gl_smoke_lighting: ambient top/bottom %d/%d (flat) %d/%d (hemisphere)\n", t0, b0, t1, b1);
    expect(std::abs(t0 - b0) <= 3, "flat ambient: top == bottom");
    expect(t1 > b1 + 30, "hemisphere: sky-facing brighter than ground-facing");
    expect(t1 > t0 && b1 < b0, "hemisphere redistributes around the flat ambient");

    expect(fuhgl::gl::functions().glGetError() == 0, "no GL error");
    if (failures) return 1;
    std::fprintf(stderr, "gl_smoke_lighting: PASS\n");
    return 0;
}
