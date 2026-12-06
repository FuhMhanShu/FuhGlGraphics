# 1 — Your first scene

**Goal:** a ground, a metal ball and a sun, lit by the deferred renderer with shadows, tonemapped and
saved as a PNG.

## What you need to know

A frame always flows the same way (see [Engine overview](../concepts/engine-overview.md)):

```
scene graph  →  scene.fillFrame(frame)  →  frame.effects.applyTo(renderer)  →  renderer.render(...)
```

Nodes carry **components** (mesh, light, camera, water, fire, …). Effects such as shadows or tonemapping
are switched on in an effect stack on a node (`root().effects`).

## The program

```cpp
#include <fuhglgraphics/graphics.hpp>
#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>
#include "screenshot/png_writer.hpp"   // PNG helper from examples/ (add examples/ to the include path)

#include <cstdio>
#include <cstdlib>
#include <vector>

int main() {
    using namespace fuhglgraphics;
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);

    fuhgl::Window window;                                   // 1. a GL context
    if (!window.create("first-scene", 64, 64)) return 2;

    fuhgl::render::Mesh ground, ball;                       // 2. meshes
    fuhgl::render::shapes::quad(ground, 20.f, {0.4f, 0.42f, 0.45f});
    ball = fuhgl::render::makeSphere(1.f)->buildMesh(64, {0.8f, 0.6f, 0.2f},
                                                    fuhgl::render::SolidUv::Spherical);

    fuhgl::FirstPersonCamera cam;                           // 3. camera looking at the origin
    cam.position = {6.f, 4.f, 8.f};
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(fuhgl::math::Vec3{0.f, 1.f, 0.f} - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);

    scene::Scene scene;                                     // 4. scene graph
    scene.root().effects.enable(render::Effect::Tonemap);
    scene.root().effects.enable(render::Effect::CsmShadows);
    scene.root().effects.params.shadowCenter = {0.f, 1.f, 0.f};   // region the shadow map covers
    scene.root().effects.params.shadowRadius = 15.f;
    scene.root().effects.params.shadowZNear = 0.5f;
    scene.root().effects.params.shadowZFar = 60.f;
    scene.root().createChild("camera").attach<scene::CameraComponent>().camera = &cam;

    scene::Node& g = scene.root().createChild("ground");
    scene::MeshEntry& ge = g.attach<scene::MeshComponent>().addMesh(&ground);
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);   // quad is XY -> lay it on XZ
    ge.castShadow = false;
    ge.roughness = 0.9f;

    scene::Node& b = scene.root().createChild("ball");
    b.translation = {0.f, 1.f, 0.f};
    scene::MeshEntry& be = b.attach<scene::MeshComponent>().addMesh(&ball);
    be.metallic = 0.f;
    be.roughness = 0.35f;

    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.6f, -1.f, -0.4f}, {1.f, 0.9f, 0.75f}, 3.f);

    render::DeferredRenderer renderer;                      // 5. renderer + frame loop
    if (!renderer.create(960, 540, 0)) return 1;
    renderer.enableCsmShadows(1024, 4);

    scene::FrameData frame;
    scene.fillFrame(frame, nullptr, 960, 540);
    frame.effects.applyTo(renderer);
    for (int i = 0; i < 8; ++i)
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow);
    fuhgl::gl::flush();

    renderer.output().bind();
    std::vector<unsigned char> px(960 * 540 * 4);
    fuhgl::gl::readPixels(0, 0, 960, 540, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    return fuhglgraphics::screenshot::writePng("first_scene.png", px.data(), 960, 540) ? 0 : 1;
}
```

Build it by linking `FuhGlGraphics::fuhglgraphics` (see [installation](../getting-started/installation.md));
the repository's own version of this pattern is `examples/scene_screenshot/main.cpp`.

## Result

`first_scene.png`: a yellow ball on a grey plane with a soft cast shadow under a clear sky (the sphere comes from
the SDF mesher and shows its voxel-like faceting; that is how `makeSphere()` meshes look). For a window instead of a
PNG, create the `fuhgl::Window` with a real size and call `render()` every frame; the output texture is
`renderer.output()`.

## Try next

- Add `render::Effect::Bloom`, `render::Effect::Ssao`/`Hbao` and `render::Effect::Ibl` to the stack
  ([Lighting](../rendering/lighting.md), [Post-processing](../rendering/post-processing.md)).
- Try a single shadow map instead: `Effect::Shadows` and `renderer.enableShadows(1024)`
  ([Shadows](../rendering/shadows.md)).
- Everything in `scene_screenshot` (textures, instancing, lamps) is a superset of this program.

Next: [2 — Load a glTF model](02-load-gltf.md).
