// Headless P2 smoke test (label "gl_context"): a plateau box (flat top, vertical sides) on
// a ground below the mud level, all terrain material ID 1, plus a crate (material ID 10).
//   1) Effect::TerrainLayers: the plateau top turns grass (greenest), its sides rock (least
//      saturated), the low ground mud (darkest of the three); the crate is untouched; with the
//      effect off the frame equals the plain frame although the settings are set.
//   2) Effect::SurfaceWear: the crate changes (edges, grime, dust); excluded by the material
//      mask or switched off, the frame equals the plain frame.
// Skips cleanly with exit code 77 without GL.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace {

constexpr int kSkip = 77;
constexpr int W = 320, H = 240;

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_surface_layers", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_surface_layers: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_surface_layers: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

using Frame = std::vector<unsigned char>;

Frame renderFrame(fuhglgraphics::scene::Scene& scene, fuhgl::FirstPersonCamera& cam,
                  fuhglgraphics::render::DeferredRenderer& renderer,
                  const std::function<void(fuhglgraphics::scene::Effects&)>& fx) {
    using namespace fuhglgraphics;
    for (int i = 0; i < 3; ++i) {
        scene::FrameData frame;
        scene.fillFrame(frame, &cam, W, H);
        frame.effects.enable(render::Effect::Tonemap);
        frame.effects.params.terrainLayerMudLevel = 0.2f;
        frame.effects.params.terrainLayerDirt = 0.f; // deterministic: no dirt patches in the grass
        if (fx) fx(frame.effects);
        frame.effects.applyTo(renderer);
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                        frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface);
    }
    renderer.output().bind();
    Frame px(static_cast<std::size_t>(W) * H * 4, 0);
    fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    fuhgl::gl::flush();
    return px;
}

struct Rgb {
    float r = 0, g = 0, b = 0;
};

// mean color of a 7x7 block around the projection of a world point
Rgb sampleAt(const Frame& px, const fuhgl::FirstPersonCamera& cam, fuhgl::math::Vec3 p) {
    const fuhgl::math::Vec4 c = cam.viewProj(static_cast<float>(W) / H) * fuhgl::math::Vec4{p.x, p.y, p.z, 1.f};
    const int cx = static_cast<int>((c.x / c.w * 0.5f + 0.5f) * W);
    const int cy = static_cast<int>((c.y / c.w * 0.5f + 0.5f) * H);
    Rgb s;
    int n = 0;
    for (int y = cy - 3; y <= cy + 3; ++y)
        for (int x = cx - 3; x <= cx + 3; ++x) {
            if (x < 0 || y < 0 || x >= W || y >= H) continue;
            const std::size_t i = (static_cast<std::size_t>(y) * W + x) * 4;
            s.r += px[i];
            s.g += px[i + 1];
            s.b += px[i + 2];
            ++n;
        }
    if (n) s = {s.r / n, s.g / n, s.b / n};
    return s;
}

long diffSum(const Frame& a, const Frame& b) {
    long d = 0;
    for (std::size_t i = 0; i < a.size(); i += 4)
        d += std::labs((long)a[i] - b[i]) + std::labs((long)a[i + 1] - b[i + 1]) + std::labs((long)a[i + 2] - b[i + 2]);
    return d;
}

float saturation(Rgb c) {
    const float mx = std::fmax(c.r, std::fmax(c.g, c.b)), mn = std::fmin(c.r, std::fmin(c.g, c.b));
    return mx > 1e-3f ? (mx - mn) / mx : 0.f;
}

} // namespace

int main() {
    using namespace fuhglgraphics;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    scene::Scene scene;
    fuhgl::render::Mesh ground, plateau, crate;
    fuhgl::render::shapes::quad(ground, 40.f, {1, 1, 1});
    fuhgl::render::shapes::box(plateau, {2.5f, 0.8f, 2.5f}, {1, 1, 1});
    fuhgl::render::shapes::box(crate, {0.5f, 0.5f, 0.5f}, {1, 1, 1});
    scene::Node& g = scene.root().createChild("ground");
    scene::MeshEntry& ge = g.attach<scene::MeshComponent>().addMesh(&ground);
    ge.albedo = {0.5f, 0.5f, 0.5f};
    ge.roughness = 0.9f;
    ge.castShadow = false;
    ge.materialId = 1;
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    scene::Node& pn = scene.root().createChild("plateau");
    pn.translation = {2.8f, 0.8f, -3.f};
    scene::MeshEntry& pe = pn.attach<scene::MeshComponent>().addMesh(&plateau);
    pe.albedo = {0.5f, 0.5f, 0.5f};
    pe.roughness = 0.9f;
    pe.materialId = 1;
    scene::Node& cn = scene.root().createChild("crate");
    cn.translation = {-2.2f, 0.5f, -1.5f};
    cn.rotation = fuhgl::math::fromAxisAngle(0.6f, {0.f, 1.f, 0.f});
    scene::MeshEntry& ce = cn.attach<scene::MeshComponent>().addMesh(&crate);
    ce.albedo = {0.55f, 0.36f, 0.2f};
    ce.roughness = 0.7f;
    ce.materialId = 10;
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.4f, -0.8f, -0.45f}, {1.f, 0.95f, 0.85f}, 3.f);

    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 3.2f, 6.f};
    cam.fovY = fuhgl::math::radians(55.f);
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(fuhgl::math::Vec3{0.4f, 0.6f, -2.f} - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);

    render::DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.setEffectEnabled(render::Effect::Taa, false);
    renderer.skyTop = {0.16f, 0.32f, 0.64f};
    renderer.skyBottom = {0.88f, 0.84f, 0.74f};

    const Frame plain = renderFrame(scene, cam, renderer, {});
    const Frame layers = renderFrame(scene, cam, renderer, [](scene::Effects& e) { e.enable(render::Effect::TerrainLayers); });

    const fuhgl::math::Vec3 topP{2.8f, 1.6f, -3.f}, sideP{2.8f, 0.9f, -0.5f}, mudP{-0.6f, 0.f, 2.f}, crateP{-2.2f, 0.5f, -1.5f};
    const Rgb top = sampleAt(layers, cam, topP), side = sampleAt(layers, cam, sideP), mud = sampleAt(layers, cam, mudP);
    std::fprintf(stderr, "gl_smoke_surface_layers: top (%.0f %.0f %.0f) side (%.0f %.0f %.0f) mud (%.0f %.0f %.0f)\n",
                 top.r, top.g, top.b, side.r, side.g, side.b, mud.r, mud.g, mud.b);
    const float greenTop = top.g - top.r, greenSide = side.g - side.r, greenMud = mud.g - mud.r;
    if (!(greenTop > 3.f && greenTop > greenSide + 3.f && greenTop > greenMud + 3.f)) {
        std::fprintf(stderr, "gl_smoke_surface_layers: plateau top is not grass\n");
        return 1;
    }
    if (!(saturation(side) < saturation(top) && saturation(side) < 0.25f)) {
        std::fprintf(stderr, "gl_smoke_surface_layers: plateau side is not rock\n");
        return 1;
    }
    const float lumMud = mud.r + mud.g + mud.b, lumTop = top.r + top.g + top.b;
    if (!(lumMud < lumTop && mud.r > mud.b)) {
        std::fprintf(stderr, "gl_smoke_surface_layers: low ground is not mud\n");
        return 1;
    }
    const Rgb crPlain = sampleAt(plain, cam, crateP), crLayers = sampleAt(layers, cam, crateP);
    if (std::fabs(crPlain.r - crLayers.r) > 0.5f || std::fabs(crPlain.g - crLayers.g) > 0.5f) {
        std::fprintf(stderr, "gl_smoke_surface_layers: terrain layers touched the crate\n");
        return 1;
    }
    const Frame layersOff = renderFrame(scene, cam, renderer, [](scene::Effects& e) {
        e.params.terrainLayerDetail = 2.f; // settings alone change nothing
    });
    if (diffSum(plain, layersOff) != 0) {
        std::fprintf(stderr, "gl_smoke_surface_layers: terrain layers active although off\n");
        return 1;
    }

    // --- surface wear on the crate ---
    const Frame wear = renderFrame(scene, cam, renderer, [](scene::Effects& e) {
        e.enable(render::Effect::SurfaceWear);
        e.params.wearMaterialMask = 1 << 10;
        e.params.wearRadius = 0.06f;
    });
    const Frame wearMasked = renderFrame(scene, cam, renderer, [](scene::Effects& e) {
        e.enable(render::Effect::SurfaceWear);
        e.params.wearMaterialMask = 1 << 3; // nothing in the scene uses ID 3
    });
    const long dWear = diffSum(plain, wear), dMasked = diffSum(plain, wearMasked);
    std::fprintf(stderr, "gl_smoke_surface_layers: |terrain|=%ld |wear|=%ld |wear masked|=%ld\n", diffSum(plain, layers),
                 dWear, dMasked);
    if (dWear < 2000) {
        std::fprintf(stderr, "gl_smoke_surface_layers: surface wear had no visible effect\n");
        return 1;
    }
    if (dMasked != 0) {
        std::fprintf(stderr, "gl_smoke_surface_layers: surface wear ignored the material mask\n");
        return 1;
    }
    for (render::Effect e : {render::Effect::TerrainLayers, render::Effect::SurfaceWear}) {
        renderer.setEffectEnabled(e, true);
        const bool on = renderer.effectEnabled(e);
        renderer.setEffectEnabled(e, false);
        if (!on || renderer.effectEnabled(e)) {
            std::fprintf(stderr, "gl_smoke_surface_layers: toggle of '%s' failed\n", render::effectName(e));
            return 1;
        }
    }
    if (fuhgl::gl::lastError() != fuhgl::gl::Error::NoError) {
        std::fprintf(stderr, "gl_smoke_surface_layers: GL error left over\n");
        return 1;
    }
    std::fprintf(stderr, "gl_smoke_surface_layers: OK (GL %d.%d %s)\n", fuhgl::gl::version().major,
                 fuhgl::gl::version().minor, fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
