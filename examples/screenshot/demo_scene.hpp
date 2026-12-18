#pragma once
// G3 demo scene shared by the screenshot tool (examples/screenshot) and the browser demo
// (examples/web_demo, W3b): heightmap terrain, PBR props, sunset sky + IBL, sun + point lights.

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>
#include <fuhgl/skybox.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace fuhglgraphics::examples {

// Demo scene: heightmap terrain, a gold sphere centerpiece, a ring of pillars, a
// torus, sunset sky + IBL environment, sun with CSM shadows and a few point lights.
struct DemoScene {
    fuhgl::render::HeightmapTerrain terrain;
    fuhgl::render::Mesh sphere, torus;
    std::vector<fuhgl::render::Mesh> pillars;
    fuhgl::Skybox sky;
    fuhgl::render::Environment env;
    fuhgl::render::Material groundMat, goldMat, copperMat;
    std::vector<fuhgl::render::Material> pillarMats;
    std::vector<std::uint32_t> materialIds;

    bool build() {
        const fuhgl::render::procedural::Image heightImg =
            fuhgl::render::procedural::heightmap(160, 160, 7u, 5, 0.055f);
        if (!terrain.create(heightImg, 100.f, 100.f, 6.5f)) return false;

        auto sphereSolid = fuhgl::render::makeSphere(2.2f);
        sphere = sphereSolid->buildMesh(48, {0.85f, 0.7f, 0.3f}, fuhgl::render::SolidUv::Spherical);
        auto torusSolid = fuhgl::render::makeTorus(2.6f, 0.55f);
        torus = torusSolid->buildMesh(40, {0.7f, 0.45f, 0.3f}, fuhgl::render::SolidUv::Cylindrical);

        pillars.resize(6);
        const fuhgl::math::Vec3 pillarColors[6] = {
            {0.85f, 0.25f, 0.18f}, {0.20f, 0.45f, 0.90f}, {0.90f, 0.88f, 0.82f},
            {0.25f, 0.70f, 0.35f}, {0.75f, 0.55f, 0.20f}, {0.55f, 0.30f, 0.75f}};
        for (int i = 0; i < 6; ++i) {
            const float h = 2.f + static_cast<float>(i % 3) * 1.5f;
            fuhgl::render::shapes::box(pillars[i], {0.7f, h * 0.5f, 0.7f}, pillarColors[i]);
            pillarMats.push_back(fuhgl::render::materials::pbr(pillarColors[i],
                                                                (i % 2 == 0) ? 0.85f : 0.f,
                                                                (i % 2 == 0) ? 0.3f : 0.6f));
        }

        groundMat = fuhgl::render::materials::pbr({1.f, 1.f, 1.f}, 0.f, 0.95f);
        goldMat = fuhgl::render::materials::pbr({0.83f, 0.66f, 0.24f}, 1.0f, 0.22f);
        copperMat = fuhgl::render::materials::pbr({0.72f, 0.45f, 0.30f}, 1.0f, 0.35f);

        if (!sky.create()) return false;
        sky.makeGradient({0.10f, 0.22f, 0.50f}, {0.98f, 0.80f, 0.58f}, 128);
        if (!env.createFromCubemap(sky.texture(), 16, 32, 64)) {
            std::fprintf(stderr, "demo scene: IBL bake failed, continuing without env\n");
        }
        env.intensity = 0.9f;
        return true;
    }

    void fillScene(fuhgl::render::SceneView& scene, fuhgl::Camera& cam, int w, int h) {
        scene.camera = &cam;
        scene.width = w;
        scene.height = h;
        scene.aspect = static_cast<float>(w) / static_cast<float>(h);
        scene.items.push_back({&terrain.mesh(), &groundMat, fuhgl::math::Mat4{}});
        materialIds.push_back(1);
        const float cy = terrain.heightAt(0.f, 0.f);
        scene.items.push_back({&sphere, &goldMat, fuhgl::math::translate({0.f, cy + 2.3f, 0.f})});
        materialIds.push_back(2);
        scene.items.push_back(
            {&torus, &copperMat,
             fuhgl::math::translate({-9.f, terrain.heightAt(-9.f, 7.f) + 0.6f, 7.f}) *
                 fuhgl::math::rotateX(fuhgl::math::kPi * 0.5f)});
        materialIds.push_back(3);
        for (int i = 0; i < 6; ++i) {
            const float angle = static_cast<float>(i) / 6.f * fuhgl::math::kPi * 2.f;
            const float x = std::cos(angle) * 9.f, z = std::sin(angle) * 9.f;
            const float h = 2.f + static_cast<float>(i % 3) * 1.5f;
            scene.items.push_back(
                {&pillars[i], &pillarMats[i],
                 fuhgl::math::translate({x, terrain.heightAt(x, z) + h * 0.5f, z})});
            materialIds.push_back(static_cast<std::uint32_t>(10 + i));
        }
        // low sun elevation -> long, clearly visible shadows
        scene.lights.push_back(fuhgl::render::Light::directional({-0.85f, -0.55f, -0.45f},
                                                                  {1.0f, 0.82f, 0.58f}, 3.4f));
        scene.lights.push_back(fuhgl::render::Light::point({6.f, 6.f, 6.f}, {1.f, 0.55f, 0.3f}, 40.f, 40.f));
        scene.lights.push_back(fuhgl::render::Light::point({-8.f, 5.f, -6.f}, {0.35f, 0.55f, 1.f}, 35.f, 40.f));
        scene.lights.push_back(fuhgl::render::Light::point({0.f, 8.f, -10.f}, {1.f, 0.9f, 0.7f}, 30.f, 45.f));
        scene.env = &env;
        scene.fogColor = {0.98f, 0.80f, 0.58f};
        scene.fogDensity = 0.0018f;
    }
};

} // namespace fuhglgraphics::examples
