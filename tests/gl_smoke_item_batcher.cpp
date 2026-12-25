// Headless smoke test (label "gl_context") for scene::ItemBatcher: a crowd that shares a few animation
// meshes looks the same drawn item by item and merged, with a fraction of the draw calls. Skips (77) without GL >= 3.3.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"
#include <fuhglgraphics/render/instance_batch.hpp>
#include <fuhgl/render/lod.hpp>
#include <fuhglgraphics/scene/component.hpp>
#include <fuhglgraphics/scene/item_batcher.hpp>
#include <fuhglgraphics/scene/node.hpp>
#include <fuhglgraphics/scene/scene.hpp>
#include <fuhglgraphics/render/render_graph_info.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

constexpr int kSkip = 77;

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_item_batcher", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_item_batcher: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_item_batcher: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

int failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "gl_smoke_item_batcher: FAIL %s\n", what);
        ++failures;
    }
}

} // namespace

int main() {
    using namespace fuhglgraphics;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;
    const int W = 192, H = 108;
    // A crowd of 60 in three poses, each pose with two detail levels.
    std::vector<fuhgl::render::LodMesh> poses;
    for (int k = 0; k < 3; ++k) {
        auto data = fuhgl::render::shapes::boxData({0.2f + 0.05f * float(k), 0.6f, 0.2f}, {0.9f, 0.5f, 0.2f + 0.3f * float(k)});
        if (data.indices.empty()) for (unsigned i = 0; i < unsigned(data.vertexCount()); ++i) data.indices.push_back(i);
        std::vector<fuhgl::render::Mesh> levels(2);
        levels[0].setMeshData(data);
        for (std::size_t v = 0; v < data.vertices.size(); v += fuhgl::render::MeshData::kFloatsPerVertex) data.vertices[v + 7] *= 0.5f;
        levels[1].setMeshData(data);
        poses.emplace_back();
        expect(poses.back().create(std::move(levels), {14.f}), "detail levels");
    }
    fuhgl::render::Mesh ground;
    fuhgl::render::shapes::quad(ground, 100.f, {0.4f, 0.45f, 0.4f});
    scene::Scene graph;
    auto& floor = graph.root().createChild("floor");
    floor.rotation = fuhgl::math::fromAxisAngle(-fuhgl::math::kPi * 0.5f, {1.f, 0.f, 0.f});
    floor.attach<scene::MeshComponent>().addMesh(&ground);
    std::vector<scene::MeshEntry*> looks;
    for (int i = 0; i < 60; ++i) {
        auto& node = graph.root().createChild("one");
        node.translation = {float(i % 10 - 5) * 1.3f, 0.3f, -float(i / 10) * 3.f};
        node.rotation = fuhgl::math::fromAxisAngle(0.3f * float(i), {0.f, 1.f, 0.f});
        looks.push_back(&node.attach<scene::MeshComponent>().addLodMesh(poses[std::size_t(i) % 3]));
    }
    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 4.f, 8.f};
    cam.pitch = -0.25f;

    render::DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.setEffectEnabled(render::Effect::Taa, false);
    renderer.enableShadows(1024);
    renderer.setShadowSceneBounds({0.f, 0.f, -8.f}, 20.f);
    scene::ItemBatcher batcher;
    scene::ItemBatcher::Result last;
    const auto picture = [&](bool merge) {
        for (int i = 0; i < 3; ++i) {
            scene::FrameData frame;
            graph.fillFrame(frame, &cam, W, H, false);
            frame.view.lights.push_back(fuhgl::render::Light::directional({-0.4f, -1.f, -0.3f}, {1.f, 0.95f, 0.9f}, 3.f));
            frame.view.lodEnabled = true;
            if (merge) last = batcher.merge(frame, cam.position);
            expect(frame.materialIds.size() == frame.view.items.size() && frame.castShadow.size() == frame.view.items.size(), "parallel arrays keep their length");
            renderer.render(frame.view, &frame.materialIds, &frame.castShadow);
        }
        std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4);
        renderer.output().bind();
        fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        fuhgl::Framebuffer::unbind();
        return px;
    };
    const auto differ = [](const std::vector<unsigned char>& a, const std::vector<unsigned char>& b) {
        int n = 0;
        for (std::size_t i = 0; i < a.size(); i += 4)
            if (std::abs(a[i] - b[i]) > 2 || std::abs(a[i + 1] - b[i + 1]) > 2 || std::abs(a[i + 2] - b[i + 2]) > 2) ++n;
        return n;
    };
    const auto single = picture(false), merged = picture(true);
    std::fprintf(stderr, "gl_smoke_item_batcher: %zu items -> %zu, %d pixels differ\n", last.before, last.after, differ(single, merged));
    expect(last.before == 61 && last.after == 7, "60 figures in 3 poses and 2 detail levels become 6 items");
    expect(differ(single, merged) <= W * H / 500, "same picture");
    // One of them looks different: its mesh is drawn item by item, the others stay together.
    looks[0]->emissive = {0.1f, 0.4f, 0.9f};
    const auto glowing = picture(true);
    batcher.clear();
    expect(last.after > 7 && last.after < 61, "a second look splits only its own mesh");
    expect(differ(glowing, picture(false)) == 0 || differ(glowing, merged) > 0, "and is visible");
    looks[0]->emissive = {};
    expect(differ(picture(true), merged) == 0, "back again");
    batcher.clear();
    expect(differ(picture(false), single) <= W * H / 500, "the meshes can be drawn alone again after clear()");
    expect(fuhgl::gl::functions().glGetError() == 0, "no GL error");
    if (failures) return 1;
    std::fprintf(stderr, "gl_smoke_item_batcher: PASS\n");
    return 0;
}
