// Headless P6 smoke test (label "gl_context"): a panel of tagged hair ribbons (left), a tagged
// garment sheet (middle) and a plain box whose material ID is in ClothShadingSettings::
// materialMask (right), lit from the side. Checks:
//   - Effect::HairShading changes only the hair third, Effect::ClothShading only the cloth
//     thirds (sheet + masked box); the untagged ground is untouched;
//   - switching both off again reproduces the baseline frame exactly;
//   - no GL error is left over. Skips cleanly with exit code 77 without GL.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"
#include <fuhglgraphics/render/hair_cloth.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

constexpr int kSkip = 77;
constexpr int W = 240, H = 160;

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_hair_cloth", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_hair_cloth: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_hair_cloth: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

void vtx(fuhgl::render::MeshData& m, float x, float y, float z, const fuhgl::math::Vec3& c, float u, float v) {
    m.vertices.insert(m.vertices.end(), {x, y, z, 0.f, 0.f, 1.f, c.x, c.y, c.z, u, v});
}

// vertical hair ribbons facing +z, tagged like procedural::generateHair
fuhgl::render::MeshData hairPanel() {
    fuhgl::render::MeshData m;
    const fuhgl::math::Vec3 col{0.35f, 0.22f, 0.12f};
    const int strands = 40, seg = 8;
    for (int s = 0; s < strands; ++s) {
        const float x = -0.5f + static_cast<float>(s) / strands, w = 0.04f;
        const auto base = static_cast<unsigned>(m.vertexCount());
        for (int i = 0; i <= seg; ++i) {
            const float v = static_cast<float>(i) / seg, y = 1.f - v;
            const float z = 0.002f * static_cast<float>(s % 3);
            vtx(m, x - 0.5f * w, y, z, col, fuhglgraphics::render::kHairUvTag, v);
            vtx(m, x + 0.5f * w, y, z, col, fuhglgraphics::render::kHairUvTag + 1.f, v);
        }
        for (int i = 0; i < seg; ++i) {
            const unsigned a = base + 2u * static_cast<unsigned>(i);
            m.indices.insert(m.indices.end(), {a, a + 2, a + 1, a + 1, a + 2, a + 3}); // CCW toward +z
        }
    }
    return m;
}

// a garment sheet: uv.x = metres + cloth tag, uv.y = metres down
fuhgl::render::MeshData clothSheet() {
    fuhgl::render::MeshData m;
    const fuhgl::math::Vec3 col{0.25f, 0.35f, 0.55f};
    const float t = fuhglgraphics::render::kClothUvTag;
    vtx(m, -0.5f, 1.f, 0.f, col, t, 0.f);
    vtx(m, 0.5f, 1.f, 0.f, col, t + 1.f, 0.f);
    vtx(m, -0.5f, 0.f, 0.f, col, t, 1.f);
    vtx(m, 0.5f, 0.f, 0.f, col, t + 1.f, 1.f);
    m.indices = {0, 2, 1, 1, 2, 3};
    return m;
}

std::vector<unsigned char> renderFrame(fuhglgraphics::scene::Scene& scene, fuhgl::FirstPersonCamera& cam,
                                       fuhglgraphics::render::DeferredRenderer& renderer, bool hair, bool cloth) {
    using namespace fuhglgraphics;
    for (int i = 0; i < 2; ++i) {
        scene::FrameData frame;
        scene.fillFrame(frame, &cam, W, H);
        frame.effects.enable(render::Effect::Tonemap);
        if (hair) frame.effects.enable(render::Effect::HairShading);
        if (cloth) frame.effects.enable(render::Effect::ClothShading);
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

// |a - b| summed over the columns [x0, x1) and the rows above the ground line
long diffRegion(const std::vector<unsigned char>& a, const std::vector<unsigned char>& b, int x0, int x1, int y0, int y1) {
    long d = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            for (int c = 0; c < 3; ++c) {
                const std::size_t i = (static_cast<std::size_t>(y) * W + x) * 4 + c;
                d += std::labs(static_cast<long>(a[i]) - static_cast<long>(b[i]));
            }
    return d;
}

} // namespace

int main() {
    using namespace fuhglgraphics;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    scene::Scene scene;
    fuhgl::render::Mesh ground, hair, sheet, box;
    fuhgl::render::shapes::quad(ground, 30.f, {1, 1, 1});
    if (!hair.create() || !sheet.create()) return 1;
    hair.setMeshData(hairPanel());
    sheet.setMeshData(clothSheet());
    fuhgl::render::shapes::box(box, {0.45f, 0.5f, 0.3f}, {1, 1, 1});
    scene::MeshEntry& ge = scene.root().createChild("ground").attach<scene::MeshComponent>().addMesh(&ground);
    ge.albedo = {0.4f, 0.4f, 0.4f};
    ge.roughness = 0.9f;
    ge.castShadow = false;
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    auto place = [&](fuhgl::render::Mesh* m, float x, float y, std::uint32_t mat) -> scene::MeshEntry& {
        scene::Node& n = scene.root().createChild("item");
        n.translation = {x, y, 0.f};
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(m);
        e.roughness = 0.6f;
        e.castShadow = false;
        e.materialId = mat;
        return e;
    };
    place(&hair, -1.2f, 0.3f, 0);
    place(&sheet, 0.f, 0.3f, 0);
    place(&box, 1.2f, 0.8f, 7).albedo = {0.6f, 0.2f, 0.2f};
    // light from the side and slightly behind: hair lobes and cloth sheen both show
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({0.7f, -0.35f, -0.6f}, {1.f, 0.95f, 0.9f}, 3.f);

    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 0.8f, 3.2f};
    cam.fovY = fuhgl::math::radians(45.f);

    render::DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.setEffectEnabled(render::Effect::Taa, false);
    renderer.clothShading.materialMask = 1u << 7;
    renderer.hairShading.fibers = 0; // solid ribbons: deterministic coverage

    const auto base = renderFrame(scene, cam, renderer, false, false);
    const auto withHair = renderFrame(scene, cam, renderer, true, false);
    const auto withCloth = renderFrame(scene, cam, renderer, false, true);
    const auto again = renderFrame(scene, cam, renderer, false, false);

    const int third = W / 3, top = H / 4; // rows above y=top hold the panels (bottom rows: ground)
    const long hairL = diffRegion(base, withHair, 0, third, top, H), hairM = diffRegion(base, withHair, third, 2 * third, top, H),
               hairR = diffRegion(base, withHair, 2 * third, W, top, H);
    const long clothL = diffRegion(base, withCloth, 0, third, top, H), clothM = diffRegion(base, withCloth, third, 2 * third, top, H),
               clothR = diffRegion(base, withCloth, 2 * third, W, top, H);
    const long groundDiff = diffRegion(base, withHair, 0, W, 0, 8) + diffRegion(base, withCloth, 0, W, 0, 8);
    const long redo = diffRegion(base, again, 0, W, 0, H);
    std::fprintf(stderr, "gl_smoke_hair_cloth: hair L/M/R %ld/%ld/%ld cloth L/M/R %ld/%ld/%ld ground %ld redo %ld\n", hairL,
                 hairM, hairR, clothL, clothM, clothR, groundDiff, redo);
    bool ok = true;
    if (hairL < 2000 || hairM != 0 || hairR != 0) {
        std::fprintf(stderr, "gl_smoke_hair_cloth: HairShading must change the hair panel only\n");
        ok = false;
    }
    if (clothM < 2000 || clothR < 2000 || clothL != 0) {
        std::fprintf(stderr, "gl_smoke_hair_cloth: ClothShading must change the garment and the masked box only\n");
        ok = false;
    }
    if (groundDiff != 0) {
        std::fprintf(stderr, "gl_smoke_hair_cloth: untagged ground changed\n");
        ok = false;
    }
    if (redo != 0) {
        std::fprintf(stderr, "gl_smoke_hair_cloth: effects off again differs from the baseline\n");
        ok = false;
    }
    if (fuhgl::gl::lastError() != fuhgl::gl::Error::NoError) {
        std::fprintf(stderr, "gl_smoke_hair_cloth: GL error left over\n");
        ok = false;
    }
    if (!ok) return 1;
    std::fprintf(stderr, "gl_smoke_hair_cloth: OK (GL %d.%d %s)\n", fuhgl::gl::version().major, fuhgl::gl::version().minor,
                 fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
