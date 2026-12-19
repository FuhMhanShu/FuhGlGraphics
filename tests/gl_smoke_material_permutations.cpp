// Headless material-permutation smoke test (label "gl_context"): a scene with a plain ground, a
// textured wall, a textured + normal-mapped + height-mapped (POM) wall and a plain emissive box is
// rendered with DeferredRenderer::materialPermutations off and on. The frames must be bit-identical,
// the permutation path must have compiled the expected feature sets (plain, tex, tex+normal+height),
// and a second render must not compile anything new. Skips with exit code 77 without GL >= 3.3.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

constexpr int kSkip = 77;
constexpr int W = 192, H = 192;
constexpr int kTex = 64;

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_material_permutations", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_material_permutations: no GL context - SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_material_permutations: context below GL 3.3 - SKIP\n");
        return false;
    }
    return true;
}

// mode 0: checker (albedo), 1: tilted normals, 2: height bumps
fuhgl::Texture makeTex(int mode) {
    std::vector<unsigned char> data(static_cast<std::size_t>(kTex) * kTex * 4, 255);
    for (int y = 0; y < kTex; ++y)
        for (int x = 0; x < kTex; ++x) {
            unsigned char* o = &data[(static_cast<std::size_t>(y) * kTex + x) * 4];
            const bool c = ((x / 8) + (y / 8)) & 1;
            if (mode == 0) {
                o[0] = c ? 230 : 60;
                o[1] = c ? 200 : 90;
                o[2] = c ? 120 : 160;
            } else if (mode == 1) {
                o[0] = static_cast<unsigned char>(128 + 60 * std::sin(x * 0.4f));
                o[1] = static_cast<unsigned char>(128 + 60 * std::cos(y * 0.4f));
                o[2] = 220;
            } else {
                o[0] = o[1] = o[2] = c ? 255 : 90;
            }
        }
    fuhgl::Texture t(fuhgl::Texture::Target::Tex2D);
    t.bind();
    t.setImage2D(0, fuhgl::gl::GL_RGBA8, kTex, kTex, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, data.data());
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_REPEAT);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_REPEAT);
    return t;
}

std::vector<unsigned char> renderFrame(fuhglgraphics::scene::Scene& scene, fuhgl::FirstPersonCamera& cam,
                                       fuhglgraphics::render::DeferredRenderer& renderer) {
    using namespace fuhglgraphics;
    for (int i = 0; i < 3; ++i) {
        scene::FrameData frame;
        scene.fillFrame(frame, &cam, W, H);
        frame.effects.enable(render::Effect::Tonemap);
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

} // namespace

int main() {
    using namespace fuhglgraphics;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    fuhgl::Texture albedoTex = makeTex(0), normalTex = makeTex(1), heightTex = makeTex(2);
    scene::Scene scene;
    fuhgl::render::Mesh quad, ground, box;
    fuhgl::render::shapes::quad(quad, 2.f, {1, 1, 1});
    fuhgl::render::shapes::quad(ground, 20.f, {0.35f, 0.42f, 0.3f});
    fuhgl::render::shapes::box(box, {0.8f, 0.8f, 0.8f}, {0.8f, 0.3f, 0.2f});

    auto addQuad = [&](const char* name, float x) -> scene::MeshEntry& {
        scene::Node& n = scene.root().createChild(name);
        n.translation = {x, 2.f, 0.f};
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(&quad);
        e.castShadow = false;
        e.materialId = 2;
        e.roughness = 0.7f;
        return e;
    };
    scene::MeshEntry& plainWall = addQuad("tex", -2.4f);
    plainWall.albedoTexture = &albedoTex;
    scene::MeshEntry& pom = addQuad("pom", 0.f);
    pom.albedoTexture = &albedoTex;
    pom.normalMap = &normalTex;
    pom.heightMap = &heightTex;
    pom.parallaxScale = 0.06f;
    pom.parallaxLayers = 16;
    scene::MeshEntry& nm = addQuad("normalOnly", 2.4f);
    nm.normalMap = &normalTex;
    nm.albedo = {0.7f, 0.7f, 0.9f};

    scene::Node& g = scene.root().createChild("ground");
    scene::MeshEntry& ge = g.attach<scene::MeshComponent>().addMesh(&ground);
    ge.castShadow = false;
    ge.materialId = 1;
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    scene::Node& b = scene.root().createChild("box");
    b.translation = {0.f, 0.4f, 1.6f};
    scene::MeshEntry& be = b.attach<scene::MeshComponent>().addMesh(&box);
    be.emissive = {0.4f, 0.1f, 0.05f};
    be.castShadow = false;
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.25f, -0.85f, -0.45f}, {1.f, 0.95f, 0.85f}, 2.5f);

    fuhgl::FirstPersonCamera cam;
    cam.position = {1.2f, 2.4f, 6.5f};
    cam.fovY = fuhgl::math::radians(60.f);
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(fuhgl::math::Vec3{0.f, 1.6f, 0.f} - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);

    render::DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.setEffectEnabled(render::Effect::Taa, false); // deterministic frames
    renderer.skyTop = {0.2f, 0.4f, 0.75f};
    renderer.skyBottom = {0.9f, 0.85f, 0.72f};

    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) {
            std::fprintf(stderr, "FAIL %s\n", what);
            ++failures;
        }
    };

    renderer.materialPermutations = false;
    const auto generic = renderFrame(scene, cam, renderer);
    check(renderer.materialVariantCount() == 0, "no variants while off");

    renderer.materialPermutations = true;
    const auto perm = renderFrame(scene, cam, renderer);
    // ground/box plain (0), textured (1), tex+normal+height (7), normal only (2)
    check(renderer.materialVariantCount() == 4, "four feature sets compiled");
    check(generic == perm, "permutation frame is bit-identical to the generic program");
    long lit = 0;
    for (std::size_t i = 0; i < perm.size(); i += 4) lit += perm[i] + perm[i + 1] + perm[i + 2] > 30 ? 1 : 0;
    check(lit > W * H / 4, "frame is not black");

    renderFrame(scene, cam, renderer);
    check(renderer.materialVariantCount() == 4, "no new variants on the second frame");

    pom.heightMap = nullptr; // the wall drops the POM march: feature set 3 (tex + normal) is new
    const auto perm2 = renderFrame(scene, cam, renderer);
    check(renderer.materialVariantCount() == 5, "a new feature set compiles on demand");
    renderer.materialPermutations = false;
    check(renderFrame(scene, cam, renderer) == perm2, "off/on identical after the change too");

    if (failures == 0) std::printf("gl_smoke_material_permutations: ok\n");
    return failures == 0 ? 0 : 1;
}
