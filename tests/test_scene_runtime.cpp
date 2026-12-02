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
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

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

    // --- B3b runtime view: deep tree, world matrices == composed local matrices ---
    Scene deep;
    Node* cursor = &deep.root();
    m::Mat4 expected = m::Mat4{}; // manual reference: compose local matrices down the chain
    for (int i = 0; i < 32; ++i) {
        cursor = &cursor->createChild("d" + std::to_string(i));
        cursor->translation = {0.5f, 0.1f, -0.25f};
        cursor->rotation = m::fromAxisAngle(0.05f * (i + 1), m::normalize(m::Vec3{0.f, 1.f, 0.f}));
        cursor->scale = {1.01f, 1.f, 0.99f};
        expected = expected * cursor->localMatrix();
    }
    MeshComponent& deepMesh = cursor->attach<MeshComponent>();
    deepMesh.addMesh(&mesh).hasAabb = true;
    deepMesh.meshes[0].aabbMin = {-0.5f, -0.5f, -0.5f};
    deepMesh.meshes[0].aabbMax = {0.5f, 0.5f, 0.5f};
    deep.updateWorldTransforms();
    for (int i = 0; i < 16; ++i) CHECK_NEAR(cursor->worldMatrix().m[i], expected.m[i], 1e-4);
    CHECK(deep.root().hasAabb()); // the AABB propagated up the whole chain

    // structure stamp: a new child appears in the NEXT fill without a manual rebuild
    FrameData deepFrame;
    deep.fillFrame(deepFrame, &cam, 64, 64, false);
    CHECK(deepFrame.view.items.size() == 1);
    Node& extra = cursor->createChild("extra");
    extra.attach<MeshComponent>().addMesh(&mesh);
    deep.fillFrame(deepFrame, &cam, 64, 64, false);
    CHECK(deepFrame.view.items.size() == 2); // rebuilt on the changed stamp
    CHECK(deep.root().childCount() > 0 && extra.parent() == cursor);

    // frustum culling parity: the flat traversal skips culled subtrees like the recursion
    Scene cullScene;
    Node& far = cullScene.root().createChild("far");
    far.translation = {500.f, 0.f, 0.f};
    far.attach<MeshComponent>().addMesh(&mesh);
    Node& farChild = far.createChild("farChild");
    farChild.attach<MeshComponent>().addMesh(&mesh);
    Node& near = cullScene.root().createChild("near");
    near.attach<MeshComponent>().addMesh(&mesh);
    cullScene.fillFrame(deepFrame, &cam, 64, 64, true);
    const std::size_t culledItems = deepFrame.view.items.size();
    CHECK(culledItems == 1); // only the near node (the far subtree is skipped by depth)
    cullScene.fillFrame(deepFrame, &cam, 64, 64, false);
    CHECK(deepFrame.view.items.size() == culledItems + 2); // far + farChild appear

    // --- B3b measurement: ~100k nodes, flat update + fill (reference: docs/ARCHITECTURE.md
    // B3a measured 100k nodes at 30.6 ms fill wall time after the B3a fixes) ---
    {
        Scene bench;
        std::vector<Node*> level{&bench.root()};
        std::size_t built = 1;
        while (built < 100000) { // breadth-first, fanout 10: 1 + 10 + ... + 10^5
            std::vector<Node*> next;
            for (Node* p : level)
                for (int i = 0; i < 10 && built < 100000; ++i) {
                    next.push_back(&p->createChild("n"));
                    ++built;
                }
            level = std::move(next);
        }
        bench.updateWorldTransforms(); // first pass: also builds the flat records
        auto t0 = std::chrono::steady_clock::now();
        bench.updateWorldTransforms();
        auto t1 = std::chrono::steady_clock::now();
        const double updateMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        FrameData benchFrame;
        bench.fillFrame(benchFrame, &cam, 64, 64, false);
        auto t2 = std::chrono::steady_clock::now();
        const double fillMs = std::chrono::duration<double, std::milli>(t2 - t1).count();
        std::fprintf(stderr, "scene runtime view: %zu nodes, update %.2f ms, fill %.2f ms\n",
                     bench.runtimeView().size(), updateMs, fillMs);
    }
}
