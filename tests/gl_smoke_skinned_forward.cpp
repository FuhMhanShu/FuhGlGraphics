// Headless smoke test of render::SkinnedForwardPass (label "gl_context"; runs from OpenGL 3.1 on): a bent tube
// with 256 joints is skinned on the GPU and, for comparison, on the CPU. Both pictures must match, and the
// bent tube must differ from the straight one. Skips with 77 without a context.
#include "gl_smoke_support.hpp"

#include <fuhglgraphics/render/skinned_forward.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
constexpr int kSize = 192, kRings = 256, kSides = 12;
using namespace fuhgl::math;

void tube(fuhgl::render::MeshData& mesh, fuhglgraphics::anim::SkinWeights& skin, std::vector<Mat4>& palette) {
    for (int r = 0; r < kRings; ++r)
        for (int s = 0; s < kSides; ++s) {
            const float a = 2.f * kPi * static_cast<float>(s) / kSides, y = 2.f * static_cast<float>(r) / (kRings - 1);
            for (const float f : {0.2f * std::cos(a), y, 0.2f * std::sin(a), std::cos(a), 0.f, std::sin(a), 1.f, 1.f, 1.f, 0.f, 0.f}) mesh.vertices.push_back(f);
            const int next = r + 1 < kRings ? r + 1 : r;
            for (const int j : {r, next, 0, 0}) skin.joints.push_back(static_cast<std::uint8_t>(j));
            for (const float w : {0.6f, 0.4f, 0.f, 0.f}) skin.weights.push_back(w);
        }
    for (unsigned r = 0; r + 1 < kRings; ++r)
        for (unsigned s = 0; s < kSides; ++s) {
            const unsigned a = r * kSides + s, b = r * kSides + (s + 1) % kSides, c = a + kSides, d = b + kSides;
            for (const unsigned i : {a, c, b, b, c, d}) mesh.indices.push_back(i);
        }
    // each ring turns a little more than the one below: the last joint (255) matters most
    Mat4 world{};
    for (int r = 0; r < kRings; ++r) {
        const float y = 2.f * static_cast<float>(r) / (kRings - 1);
        world = world * translate({0.f, r ? 2.f / (kRings - 1) : 0.f, 0.f}) * rotateZ(-1.4f / kRings);
        palette.push_back(world * translate({0.f, -y, 0.f}));
    }
}
} // namespace

int main() {
    using namespace fuhglgraphics;
#ifndef _WIN32
    setenv("FUHGL_BACKEND", "surfaceless", 0);
#endif
    fuhgl::Window window;
    if (!window.create("gl_smoke_skinned_forward", 64, 64) || !anim::GpuSkinner::supported()) {
        std::fprintf(stderr, "gl_smoke_skinned_forward: no usable context — SKIP\n");
        return 77;
    }
    fuhgl::render::MeshData mesh, bent;
    anim::SkinWeights skin;
    std::vector<Mat4> palette;
    tube(mesh, skin, palette);
    anim::skinMeshCpu(mesh, skin, palette, bent);

    fuhgl::Renderbuffer color, depth;
    fuhgl::Framebuffer target;
    if (!color.create() || !depth.create() || !target.create()) return 1;
    color.bind(); color.storage(fuhgl::gl::GL_RGBA8, kSize, kSize);
    depth.bind(); depth.storage(fuhgl::gl::GL_DEPTH_COMPONENT24, kSize, kSize);
    target.bind();
    target.attachRenderbuffer(fuhgl::Framebuffer::Attachment::Color0, color);
    target.attachRenderbuffer(fuhgl::Framebuffer::Attachment::Depth, depth);
    if (!target.isComplete()) return 1;

    render::SkinnedForwardPass pass;
    anim::GpuSkinner gpu, cpu;
    if (!pass.create() || !gpu.create(mesh, skin) || !cpu.create(bent, skin)) return 1; // cpu keeps the identity palette
    fuhgl::FirstPersonCamera camera;
    camera.position = {0.3f, 1.f, 3.4f};
    const render::SkinnedPart part{0, static_cast<int>(mesh.indices.size()), {0.6f, 0.35f, 0.25f}, 0.5f, 0.3f, nullptr};
    const auto picture = [&](const anim::GpuSkinner& skinner) {
        fuhgl::gl::viewport(0, 0, kSize, kSize);
        fuhgl::gl::clearColor(0.f, 0.f, 0.f, 1.f);
        fuhgl::gl::clear(fuhgl::gl::ClearBit::Color | fuhgl::gl::ClearBit::Depth);
        const render::SkinnedFigure figure{&skinner, {}, &part, 1};
        if (pass.draw(camera, 1.f, {}, &figure, 1) != mesh.indices.size() / 3) std::exit(1);
        std::vector<unsigned char> px(kSize * kSize * 4);
        fuhgl::gl::readPixels(0, 0, kSize, kSize, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        return px;
    };
    const auto different = [](const std::vector<unsigned char>& a, const std::vector<unsigned char>& b) {
        int n = 0;
        for (std::size_t i = 0; i < a.size(); i += 4)
            if (std::abs(a[i] - b[i]) + std::abs(a[i + 1] - b[i + 1]) + std::abs(a[i + 2] - b[i + 2]) > 6) ++n;
        return n;
    };
    const auto straight = picture(gpu);
    gpu.uploadPalette(palette);
    const auto onGpu = picture(gpu), onCpu = picture(cpu);
    const int wrong = different(onGpu, onCpu), moved = different(onGpu, straight);
    int drawn = 0;
    for (std::size_t i = 0; i < onGpu.size(); i += 4) drawn += onGpu[i] > 0;
    std::fprintf(stderr, "gl_smoke_skinned_forward: %d pixels drawn, GPU/CPU differ in %d, bent/straight in %d (%s)\n", drawn, wrong, moved,
                 fuhgl::gl::queryDeviceInfo().renderer.c_str());
    if (drawn < 1000 || wrong > drawn / 200 || moved < 500) return 1; // edge pixels may round differently
    if (gpu.updateVertices({})) return 1;                             // other vertex count
    if (!gpu.updateVertices(bent)) return 1;
    gpu.uploadPalette(std::vector<Mat4>(300));                        // more than the palette holds: no overrun
    if (different(picture(gpu), onCpu) > drawn / 200) return 1;
    if (fuhgl::gl::lastError() != fuhgl::gl::Error::NoError) { std::fprintf(stderr, "GL error left over\n"); return 1; }
    return 0;
}
