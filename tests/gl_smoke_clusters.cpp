// Headless smoke test (label "gl_context") for clustered lighting (DeferredRenderer::lighting.
// clusteredLights): the clustered pass must reproduce the UBO loop on <= 64 lights, must not
// depend on the tile / slice configuration, must lift the 64-light limit (300 lights), and
// the per-cluster lists must be far shorter than the light count. Prints the timing of both
// paths. Skips (77) without a GL >= 3.3 context.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

constexpr int kSkip = 77;
int failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "gl_smoke_clusters: FAIL %s\n", what);
        ++failures;
    }
}

struct Rng {
    std::uint32_t s = 4242u;
    float next() {
        s = s * 1664525u + 1013904223u;
        return static_cast<float>((s >> 8) & 0xFFFFFF) / 16777216.f;
    }
    float range(float a, float b) { return a + (b - a) * next(); }
};

} // namespace

int main() {
    using namespace fuhglgraphics::render;
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("gl_smoke_clusters", 64, 64) || !fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_clusters: no GL >= 3.3 context - SKIP\n");
        return kSkip;
    }
    const int W = 320, H = 180;
    DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.setEffectEnabled(Effect::Taa, false); // frames must be comparable (no jitter / history)
    fuhgl::gl::GLint units = 0;
    fuhgl::gl::functions().glGetIntegerv(fuhgl::gl::GL_MAX_TEXTURE_IMAGE_UNITS, &units);
    if (units < 29) {
        std::fprintf(stderr, "gl_smoke_clusters: only %d texture units - SKIP\n", static_cast<int>(units));
        return kSkip;
    }

    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 7.f, 16.f};
    cam.pitch = -0.5f;
    fuhgl::render::SceneView scene;
    scene.camera = &cam;
    scene.width = W;
    scene.height = H;
    scene.aspect = static_cast<float>(W) / H;
    fuhgl::render::Mesh ground, pillar;
    fuhgl::render::shapes::box(ground, {30.f, 0.1f, 30.f}, {1.f, 1.f, 1.f});
    fuhgl::render::shapes::box(pillar, {0.6f, 1.5f, 0.6f}, {1.f, 1.f, 1.f});
    fuhgl::render::Material gm = fuhgl::render::materials::pbr({0.6f, 0.6f, 0.6f}, 0.f, 0.7f);
    fuhgl::render::Material pm = fuhgl::render::materials::pbr({0.8f, 0.7f, 0.5f}, 0.f, 0.5f);
    scene.items.push_back({&ground, &gm, fuhgl::math::translate({0.f, -0.1f, 0.f})});
    for (int i = 0; i < 25; ++i)
        scene.items.push_back({&pillar, &pm, fuhgl::math::translate({-12.f + 6.f * static_cast<float>(i % 5), 1.5f, -20.f + 6.f * static_cast<float>(i / 5)})});

    auto makeLights = [](int n) {
        Rng rng;
        std::vector<fuhgl::render::Light> v;
        v.push_back(fuhgl::render::Light::directional({0.3f, -1.f, -0.4f}, {1.f, 0.95f, 0.9f}, 0.15f));
        for (int i = 1; i < n; ++i)
            v.push_back(fuhgl::render::Light::point({rng.range(-20.f, 20.f), rng.range(0.5f, 3.f), rng.range(-24.f, 8.f)},
                                                    {rng.range(0.4f, 1.f), rng.range(0.4f, 1.f), rng.range(0.4f, 1.f)}, 25.f,
                                                    rng.range(3.f, 6.f)));
        return v;
    };
    auto grab = [&]() {
        std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4, 0);
        renderer.output().bind();
        fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        fuhgl::Framebuffer::unbind();
        return px;
    };
    auto diff = [](const std::vector<unsigned char>& a, const std::vector<unsigned char>& b, int& maxD, double& meanD) {
        maxD = 0;
        double sum = 0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            const int d = std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
            maxD = std::max(maxD, d);
            sum += d;
        }
        meanD = sum / static_cast<double>(a.size());
    };
    auto meanLum = [](const std::vector<unsigned char>& a) {
        double s = 0;
        for (std::size_t i = 0; i < a.size(); i += 4) s += a[i] + a[i + 1] + a[i + 2];
        return s / (static_cast<double>(a.size()) / 4.0 * 3.0);
    };
    auto timeRender = [&](int frames) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < frames; ++i) renderer.render(scene);
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / frames;
    };

    // --- 1. <= 64 lights: clustered == UBO loop ----------------------------------------------
    scene.lights = makeLights(48);
    renderer.lighting.clusteredLights = false;
    renderer.render(scene);
    const auto ubo = grab();
    expect(!renderer.clusterStats().active, "UBO path reports no cluster stats");
    renderer.lighting.clusteredLights = true;
    renderer.render(scene);
    const auto clu = grab();
    if (const char* dump = std::getenv("FUHGL_CLUSTER_DUMP")) { // debugging aid: raw RGBA8 of both paths
        for (int k = 0; k < 2; ++k) {
            const auto& img = k ? clu : ubo;
            const std::string path = std::string(dump) + (k ? "_clustered.rgba" : "_ubo.rgba");
            if (FILE* f = std::fopen(path.c_str(), "wb")) { std::fwrite(img.data(), 1, img.size(), f); std::fclose(f); }
        }
    }
    int maxD = 0;
    double meanD = 0;
    diff(ubo, clu, maxD, meanD);
    std::fprintf(stderr, "gl_smoke_clusters: 48 lights UBO vs clustered: max diff %d, mean %.4f (lum %.1f)\n", maxD, meanD, meanLum(ubo));
    expect(meanLum(ubo) > 5.0, "the scene is lit");
    expect(maxD <= 3 && meanD < 0.1, "clustered reproduces the UBO loop");
    expect(renderer.clusterStats().active && renderer.clusterStats().lights == 48, "cluster stats reported");

    // --- 2. binning-independent: other tile size / slice count give the same image ------------
    renderer.lighting.clusterTilePx = 16;
    renderer.lighting.clusterSlices = 32;
    renderer.render(scene);
    const auto clu2 = grab();
    diff(clu, clu2, maxD, meanD);
    std::fprintf(stderr, "gl_smoke_clusters: tile 64/16 slices: max diff %d, mean %.4f\n", maxD, meanD);
    expect(maxD <= 2 && meanD < 0.05, "image independent of the cluster configuration");
    renderer.lighting.clusterTilePx = 64;
    renderer.lighting.clusterSlices = 16;

    // --- 3. 300 lights: the 64-light limit is gone, lists are short --------------------------
    scene.lights = makeLights(300);
    renderer.lighting.clusteredLights = false;
    renderer.render(scene);
    const auto ubo300 = grab();
    renderer.lighting.clusteredLights = true;
    renderer.render(scene);
    const auto clu300 = grab();
    const auto& st = renderer.clusterStats();
    std::fprintf(stderr, "gl_smoke_clusters: 300 lights: UBO lum %.1f vs clustered lum %.1f; clusters %d, entries %d, avg %.2f, max %d, build %.2f ms\n",
                 meanLum(ubo300), meanLum(clu300), st.clusters, st.entries, st.avgPerCluster, st.maxPerCluster, st.buildMs);
    expect(st.active && st.lights == 300 && st.globalLights == 1, "300 lights binned");
    expect(st.avgPerCluster < 30.f && st.maxPerCluster < 300, "cluster lists are far shorter than the light count");
    {   // the UBO path sees the first 64 lights only: it must match the clustered path with exactly
        // those 64 (makeLights is deterministic, a prefix), and the other 236 must add visible light.
        // (Compared directly instead of a fixed UBO/clustered ratio, which saturates in the tonemap.)
        scene.lights = makeLights(64);
        renderer.render(scene); // still clustered
        const auto clu64 = grab();
        int maxD = 0;
        double meanD = 0.0;
        diff(ubo300, clu64, maxD, meanD);
        std::fprintf(stderr, "gl_smoke_clusters: UBO/300 vs clustered/64: max diff %d, mean %.4f; clustered lum 64 %.1f -> 300 %.1f\n",
                     maxD, meanD, meanLum(clu64), meanLum(clu300));
        expect(meanD < 0.002, "the UBO path with 300 lights equals the first 64 lights");
        expect(meanLum(clu300) > meanLum(clu64) * 1.1, "all 300 lights contribute (UBO path only sees 64)");
    }

    // --- 4. timing (informational): UBO loop vs clustered at 64 lights, clustered at 300 ------
    scene.lights = makeLights(64);
    renderer.lighting.clusteredLights = false;
    renderer.render(scene);
    const double tUbo64 = timeRender(8);
    renderer.lighting.clusteredLights = true;
    renderer.render(scene);
    const double tCl64 = timeRender(8);
    scene.lights = makeLights(300);
    renderer.render(scene);
    const double tCl300 = timeRender(8);
    std::fprintf(stderr, "gl_smoke_clusters: frame ms (llvmpipe %dx%d): UBO/64 %.1f, clustered/64 %.1f, clustered/300 %.1f\n", W, H, tUbo64, tCl64, tCl300);

    // --- glass sees the lights of its cluster (the UBO path only feeds the first 8 point lights) ---
    {
        fuhgl::render::Mesh ball = fuhgl::render::makeSphere(1.2f)->buildMesh(40, {1.f, 1.f, 1.f});
        std::vector<GlassItem> glass(1);
        glass[0].mesh = &ball;
        glass[0].model = fuhgl::math::translate({0.f, 1.6f, 6.f});
        glass[0].material = crystalGlass();
        glass[0].material.roughness = 0.4f; // broad highlights: the lit area is large enough to measure
        std::vector<fuhgl::render::Light> lights;
        lights.push_back(fuhgl::render::Light::directional({0.3f, -1.f, -0.4f}, {1.f, 0.95f, 0.9f}, 0.15f));
        for (int i = 0; i < 8; ++i) // fill the glass pass's 8 slots with far, dim lights
            lights.push_back(fuhgl::render::Light::point({-18.f + 4.f * static_cast<float>(i), 1.f, -22.f}, {1.f, 1.f, 1.f}, 6.f, 0.5f));
        lights.push_back(fuhgl::render::Light::point({1.5f, 4.5f, 9.f}, {1.f, 0.9f, 0.8f}, 14.f, 60.f)); // the 9th: next to the ball
        scene.lights = lights;
        renderer.setGlass(&glass);
        renderer.setEffectEnabled(Effect::Glass, true);
        renderer.lighting.clusteredLights = false;
        renderer.render(scene);
        const auto glassUbo = grab();
        renderer.lighting.clusteredLights = true;
        renderer.render(scene);
        const auto glassCl = grab();
        int maxD = 0;
        double meanD = 0;
        diff(glassUbo, glassCl, maxD, meanD);
        std::fprintf(stderr, "gl_smoke_clusters: glass UBO(8 lights) vs clustered: max diff %d mean %.4f, mean lum %.3f -> %.3f\n", maxD,
                     meanD, meanLum(glassUbo), meanLum(glassCl));
        expect(maxD > 20, "glass shows the 9th light only on the clustered path");
        expect(meanLum(glassCl) > meanLum(glassUbo), "the extra light brightens the glass");
        renderer.setGlass(nullptr);
        renderer.setEffectEnabled(Effect::Glass, false);
    }

    // --- point shadow follows the global light index, also beyond the 64-light UBO window ---
    {
        auto shadowDelta = [&](int idx, bool clustered, double& lumOff, double& lumOn) {
            scene.lights = makeLights(150);
            for (auto& l : scene.lights) l.intensity *= 0.03f; // dim fill: the shadowed light must not be saturated away
            scene.lights[idx] = fuhgl::render::Light::point({0.f, 2.f, 8.f}, {1.f, 1.f, 1.f}, 60.f, 14.f);
            renderer.lighting.clusteredLights = clustered;
            renderer.disablePointShadow();
            renderer.render(scene);
            const auto off = grab();
            renderer.enablePointShadow(idx, 512);
            renderer.setEffectEnabled(Effect::PointShadows, true);
            renderer.render(scene);
            const auto on = grab();
            renderer.disablePointShadow();
            int maxD = 0;
            double meanD = 0;
            diff(off, on, maxD, meanD);
            lumOff = meanLum(off);
            lumOn = meanLum(on);
            return maxD;
        };
        double l0 = 0, l1 = 0;
        {
            // one light above a slab: the cube shadow must darken the ground below it
            fuhgl::render::Mesh slab;
            fuhgl::render::shapes::box(slab, {5.f, 0.1f, 5.f}, {1.f, 1.f, 1.f});
            scene.items.push_back({&slab, &gm, fuhgl::math::translate({0.f, 3.f, 6.f})});
            scene.lights.clear();
            scene.lights.push_back(fuhgl::render::Light::point({0.f, 7.f, 6.f}, {1.f, 1.f, 1.f}, 60.f, 14.f));
            renderer.lighting.clusteredLights = false;
            renderer.disablePointShadow();
            renderer.render(scene);
            const auto a = grab();
            renderer.enablePointShadow(0, 512);
            renderer.setEffectEnabled(Effect::PointShadows, true);
            renderer.render(scene);
            const auto b = grab();
            int md = 0;
            double mn = 0;
            diff(a, b, md, mn);
            expect(md > 40 && meanLum(b) < meanLum(a) * 0.9, "point cube shadow: a slab shadows the ground below it");
            renderer.disablePointShadow();
            scene.items.pop_back();
        }
        const int dLow = shadowDelta(5, true, l0, l1);
        std::fprintf(stderr, "gl_smoke_clusters: point shadow on light #5 (clustered): max diff %d, lum %.3f -> %.3f\n", dLow, l0, l1);
        expect(dLow > 20, "control: point shadow works on a low light index");
        const int dHigh = shadowDelta(120, true, l0, l1);
        std::fprintf(stderr, "gl_smoke_clusters: point shadow on light #120 (clustered): max diff %d, lum %.3f -> %.3f\n", dHigh, l0, l1);
        expect(dHigh > 20, "point shadow works for a light index > 64 on the clustered path");
        expect(l1 < l0, "the shadow darkens the scene");
    }

    if (failures) return 1;
    std::fprintf(stderr, "gl_smoke_clusters: ok\n");
    return 0;
}
