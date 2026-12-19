// Headless P8 smoke test (label "gl_context"): two copies of one scanned rock
// (procedural::makeScanRock, small settings) side by side. Only the left copy's material is
// registered with DeferredRenderer::setScanMaterial. Checks:
//   - Effect::ScanMaterials changes the left rock and nothing else (right rock + ground exact);
//   - with the effect off the registered material renders exactly like the baseline;
//   - clearScanMaterial() makes the effect a no-op again;
//   - no GL error is left over. Skips cleanly with exit code 77 without GL.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"
#include <fuhglgraphics/procedural/scan_asset.hpp>
#include <fuhglgraphics/render/scan_material.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

namespace {

constexpr int kSkip = 77;
constexpr int W = 240, H = 160;

/// procedural::ScanImage -> texture (render/ only takes raw RGBA8: no render -> procedural edge)
std::unique_ptr<fuhgl::Texture> uploadImage(const fuhglgraphics::procedural::ScanImage& img, bool repeat) {
    return fuhglgraphics::render::uploadScanImage(img.width, img.height, img.pixels.data(), repeat);
}

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_scan_asset", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_scan_asset: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_scan_asset: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

std::vector<unsigned char> renderFrame(fuhglgraphics::scene::Scene& scene, fuhgl::FirstPersonCamera& cam,
                                       fuhglgraphics::render::DeferredRenderer& renderer, bool on) {
    using namespace fuhglgraphics;
    for (int i = 0; i < 2; ++i) {
        scene::FrameData frame;
        scene.fillFrame(frame, &cam, W, H);
        frame.effects.enable(render::Effect::Tonemap);
        if (on) frame.effects.enable(render::Effect::ScanMaterials);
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

    procedural::ScanRockParams p;
    p.seed = 5;
    p.radius = 0.5f;
    p.highSubdivisions = 4;
    p.lowTriangles = 500;
    p.lodLevels = 1;
    p.textureHeight = 64;
    p.aoRays = 6;
    const procedural::ScanAsset asset = procedural::makeScanRock(p);
    auto albedo = uploadImage(asset.albedo, false);
    auto normal = uploadImage(asset.normal, false);
    auto orm = uploadImage(asset.orm, false);
    auto detailN = uploadImage(procedural::makeDetailNormal(64, 3), true);
    auto detailA = uploadImage(procedural::makeDetailAlbedo(64, 3), true);
    if (!albedo || !normal || !orm || !detailN || !detailA) return 1;
    fuhgl::render::Material scanned, plain; // same maps; only `scanned` gets the P8 entry
    for (fuhgl::render::Material* m : {&scanned, &plain}) {
        m->builtinShader = true;
        m->albedoTexture = albedo.get();
        m->normalMap = normal.get();
        m->roughness = asset.meanRoughness;
    }
    fuhgl::render::Mesh rock;
    if (!rock.create()) return 1;
    rock.setMeshData(asset.lods[0]);

    scene::Scene scene;
    fuhgl::render::Mesh ground;
    fuhgl::render::shapes::quad(ground, 30.f, {1, 1, 1});
    scene::MeshEntry& ge = scene.root().createChild("ground").attach<scene::MeshComponent>().addMesh(&ground);
    ge.albedo = {0.4f, 0.4f, 0.4f};
    ge.roughness = 0.9f;
    ge.castShadow = false;
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    auto place = [&](float x, fuhgl::render::Material* m) {
        scene::Node& n = scene.root().createChild("rock");
        n.translation = {x, 0.45f, 0.f};
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(&rock);
        e.material = m;
        e.castShadow = false;
    };
    place(-0.75f, &scanned);
    place(0.75f, &plain);
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({0.4f, -0.6f, -0.6f}, {1.f, 0.95f, 0.9f}, 3.f);

    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 0.9f, 2.2f};
    cam.pitch = -0.2f;
    cam.fovY = fuhgl::math::radians(50.f);

    render::DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.setEffectEnabled(render::Effect::Taa, false);
    render::ScanMaterial sm;
    sm.orm = orm.get();
    sm.detailNormal = detailN.get();
    sm.detailAlbedo = detailA.get();
    sm.detailFadeEnd = 20.f;
    renderer.setScanMaterial(&scanned, sm);
    renderer.setScanMaterial(&plain, render::ScanMaterial{}); // no maps: no entry
    const bool registry = renderer.scanMaterial(&scanned) != nullptr && renderer.scanMaterial(&plain) == nullptr;

    const auto base = renderFrame(scene, cam, renderer, false);
    const auto on = renderFrame(scene, cam, renderer, true);
    const auto offAgain = renderFrame(scene, cam, renderer, false);
    renderer.clearScanMaterial(&scanned);
    const auto cleared = renderFrame(scene, cam, renderer, true);

    const int half = W / 2;
    const long left = diffRegion(base, on, 0, half, 0, H), right = diffRegion(base, on, half, W, 0, H);
    const long redo = diffRegion(base, offAgain, 0, W, 0, H), clr = diffRegion(base, cleared, 0, W, 0, H);
    std::fprintf(stderr, "gl_smoke_scan_asset: left %ld right %ld redo %ld cleared %ld registry %d\n", left, right, redo,
                 clr, registry ? 1 : 0);
    bool ok = registry;
    if (left < 3000 || right != 0) {
        std::fprintf(stderr, "gl_smoke_scan_asset: ScanMaterials must change the registered rock only\n");
        ok = false;
    }
    if (redo != 0 || clr != 0) {
        std::fprintf(stderr, "gl_smoke_scan_asset: effect off / cleared entry must reproduce the baseline\n");
        ok = false;
    }
    if (fuhgl::gl::lastError() != fuhgl::gl::Error::NoError) {
        std::fprintf(stderr, "gl_smoke_scan_asset: GL error left over\n");
        ok = false;
    }
    if (!ok) return 1;
    std::fprintf(stderr, "gl_smoke_scan_asset: OK (GL %d.%d %s)\n", fuhgl::gl::version().major, fuhgl::gl::version().minor,
                 fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
