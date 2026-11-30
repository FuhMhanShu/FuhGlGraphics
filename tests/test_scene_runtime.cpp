// Unit tests for the Milestone B3a scene-runtime hot paths: direct TRS composition, exact
// (Arvo) world AABBs, persistent inline presets and capacity-keeping FrameData reuse.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/scene/component.hpp>
#include <fuhglgraphics/scene/node.hpp>
#include <fuhglgraphics/scene/scene.hpp>

#include <fuhgl/cam.hpp>
#include <fuhgl/math.hpp>

#include <algorithm>
#include <cmath>

using namespace fuhglgraphics::scene;
namespace m = fuhgl::math;

void runSceneRuntimeTests() {
    // --- localMatrix == translate * rotate * scale (the former formula) ---
    Node n("trs");
    n.translation = {1.5f, -2.f, 3.25f};
    n.rotation = m::fromAxisAngle(0.7f, m::normalize(m::Vec3{0.3f, 1.f, -0.2f}));
    n.scale = {2.f, 0.5f, 3.f};
    const m::Mat4 ref = m::translate(n.translation) * m::toMat4(m::normalize(n.rotation)) * m::scale(n.scale);
    const m::Mat4 got = n.localMatrix();
    for (int i = 0; i < 16; ++i) CHECK_NEAR(got.m[i], ref.m[i], 1e-6);

    // --- world AABB (Arvo) == AABB of the 8 transformed corners ---
    Scene scene;
    Node& parent = scene.root().createChild("p");
    parent.rotation = m::fromAxisAngle(0.4f, m::Vec3{0.f, 0.f, 1.f});
    parent.translation = {3.f, 1.f, -2.f};
    Node& child = parent.createChild("c");
    child.rotation = m::fromAxisAngle(1.1f, m::normalize(m::Vec3{1.f, 0.5f, 0.f}));
    child.scale = {1.f, 2.f, 0.5f};
    MeshComponent& mc = child.attach<MeshComponent>();
    fuhgl::render::Mesh mesh; // CPU-side object only (no GL needed for fill)
    MeshEntry& e = mc.addMesh(&mesh);
    e.hasAabb = true;
    e.aabbMin = {-1.f, -0.5f, -2.f};
    e.aabbMax = {2.f, 0.5f, 1.f};
    e.localOffset = m::translate({0.5f, 0.f, 0.f});
    scene.updateWorldTransforms();
    m::Vec3 mn, mx;
    child.worldAabb(mn, mx);
    const m::Mat4 w = child.worldMatrix() * e.localOffset;
    m::Vec3 cmn{1e9f, 1e9f, 1e9f}, cmx{-1e9f, -1e9f, -1e9f};
    for (int i = 0; i < 8; ++i) {
        const m::Vec4 p = w * m::Vec4{(i & 1) ? e.aabbMax.x : e.aabbMin.x, (i & 2) ? e.aabbMax.y : e.aabbMin.y,
                                      (i & 4) ? e.aabbMax.z : e.aabbMin.z, 1.f};
        cmn = {std::min(cmn.x, p.x), std::min(cmn.y, p.y), std::min(cmn.z, p.z)};
        cmx = {std::max(cmx.x, p.x), std::max(cmx.y, p.y), std::max(cmx.z, p.z)};
    }
    CHECK(child.hasAabb());
    CHECK_NEAR(mn.x, cmn.x, 1e-5); CHECK_NEAR(mn.y, cmn.y, 1e-5); CHECK_NEAR(mn.z, cmn.z, 1e-5);
    CHECK_NEAR(mx.x, cmx.x, 1e-5); CHECK_NEAR(mx.y, cmx.y, 1e-5); CHECK_NEAR(mx.z, cmx.z, 1e-5);

    // --- inline presets persist (stable pointers) and follow edits; FrameData reuse ---
    e.albedo = {0.2f, 0.4f, 0.6f};
    fuhgl::FirstPersonCamera cam;
    FrameData frame;
    scene.fillFrame(frame, &cam, 64, 64, false);
    CHECK(frame.view.items.size() == 1 && frame.materialIds.size() == 1 && frame.castShadow.size() == 1);
    const fuhgl::render::Material* first = frame.view.items[0].material;
    CHECK(first && first->builtinShader && first->albedo.y == 0.4f);
    const std::size_t cap = frame.view.items.capacity();
    e.albedo = {0.9f, 0.1f, 0.1f};
    e.roughness = 0.25f;
    scene.fillFrame(frame, &cam, 64, 64, false);
    CHECK(frame.view.items.size() == 1);                        // cleared, not appended
    CHECK(frame.view.items[0].material == first);               // same preset object
    CHECK(first->albedo.x == 0.9f && first->roughness == 0.25f); // synced in place
    CHECK(frame.view.items.capacity() >= cap);                   // capacity kept
    // a second entry: presets resized, both drawn
    mc.addMesh(&mesh).albedo = {0.f, 1.f, 0.f};
    scene.fillFrame(frame, &cam, 64, 64, false);
    CHECK(frame.view.items.size() == 2 && frame.view.items[1].material->albedo.y == 1.f);
    // explicit material wins over the inline preset
    fuhgl::render::Material explicitMat;
    explicitMat.builtinShader = true;
    mc.meshes[0].material = &explicitMat;
    scene.fillFrame(frame, &cam, 64, 64, false);
    CHECK(frame.view.items[0].material == &explicitMat);
    // component type queries
    CHECK(mc.asMesh() == &mc && mc.asWater() == nullptr && mc.asTerrain() == nullptr);
}
