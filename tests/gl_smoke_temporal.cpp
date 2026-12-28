// Headless smoke test (label "gl_context") for the shared temporal state of the deferred
// renderer: TAA accumulates history on a static camera, a camera cut (teleport) is detected
// automatically and drops the history - the first frame after the cut is then identical to
// the first frame of a fresh renderer (no ghosting), while with detection off the old image
// bleeds in. Skips (77) without a GL >= 3.3 context.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"
#include <fuhglgraphics/shader/embedded_shaders.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

constexpr int kSkip = 77;
int failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "gl_smoke_temporal: FAIL %s\n", what);
        ++failures;
    }
}

// Resolve the real embedded shader at a single pixel with a deliberately skewed 3x3
// neighbourhood. Full componentwise extrema are retained, even for an isolated
// bright/dark sample. This catches accidental replacement of the resolve's envelope,
// and verifies its blend/reset behaviour independently of the 3D scene.
void checkTaaResolve() {
    namespace g = fuhgl::gl;
    static constexpr int size = 3;
    using Pixels = std::array<unsigned char, size * size * 4>;
    using Pixel = std::array<unsigned char, 4>;
    const auto pixelAt = [](Pixels& pixels, int index, const Pixel& value) {
        for (int c = 0; c < 4; ++c) pixels[4 * index + c] = value[c];
    };
    Pixels current{}, motion{}, history{}, still{};
    for (int i = 0; i < size * size; ++i) {
        pixelAt(current, i, {64, 128, 192, 255});
        pixelAt(history, i, {255, 0, 255, 255});
        pixelAt(still, i, {0, 0, 0, 255});
    }
    pixelAt(current, 0, {224, 32, 240, 255});
    pixelAt(current, 8, {16, 240, 16, 255});

    fuhgl::Shader vertex, fragment;
    fuhgl::Program program;
    const auto* vertexSource = fuhglgraphics::shader::embeddedSource("deferred/fullscreen.vert");
    const auto* fragmentSource = fuhglgraphics::shader::embeddedSource("deferred/taa.frag");
    if (!vertex.create(fuhgl::Shader::Type::Vertex) || !vertex.compile(vertexSource) ||
        !fragment.create(fuhgl::Shader::Type::Fragment) || !fragment.compile(fragmentSource) ||
        !program.create()) {
        expect(false, "compile embedded TAA resolve");
        return;
    }
    program.attach(vertex);
    program.attach(fragment);
    if (!program.link()) {
        expect(false, "link embedded TAA resolve");
        return;
    }

    fuhgl::Texture currentTexture, motionTexture, historyTexture, stillTexture, outputTexture;
    const auto makeTexture = [](fuhgl::Texture& texture, const unsigned char* pixels) {
        if (!texture.create(fuhgl::Texture::Target::Tex2D)) return false;
        texture.bind();
        texture.setImage2D(0, g::GL_RGBA8, size, size, g::GL_RGBA, g::GL_UNSIGNED_BYTE, pixels);
        texture.setParameteri(g::GL_TEXTURE_MIN_FILTER, g::GL_NEAREST);
        texture.setParameteri(g::GL_TEXTURE_MAG_FILTER, g::GL_NEAREST);
        texture.setParameteri(g::GL_TEXTURE_WRAP_S, g::GL_CLAMP_TO_EDGE);
        texture.setParameteri(g::GL_TEXTURE_WRAP_T, g::GL_CLAMP_TO_EDGE);
        return true;
    };
    if (!makeTexture(currentTexture, current.data()) || !makeTexture(motionTexture, motion.data()) ||
        !makeTexture(historyTexture, history.data()) || !makeTexture(stillTexture, still.data()) ||
        !makeTexture(outputTexture, nullptr)) {
        expect(false, "create TAA resolve textures");
        return;
    }
    fuhgl::Framebuffer output;
    fuhgl::VertexArray fullscreen;
    if (!output.create() || !fullscreen.create()) {
        expect(false, "create TAA resolve framebuffer and VAO");
        return;
    }
    output.bind();
    output.attachTexture2D(fuhgl::Framebuffer::Attachment::Color0, outputTexture);
    if (!output.isComplete()) {
        fuhgl::Framebuffer::unbind();
        expect(false, "complete TAA resolve framebuffer");
        return;
    }
    g::viewport(0, 0, size, size);
    g::disable(g::Cap::DepthTest);
    g::disable(g::Cap::Blend);
    g::disable(g::Cap::CullFace);
    g::disable(g::Cap::ScissorTest);
    program.use();
    program.setUniform("uCur", 0);
    program.setUniform("uMotion", 1);
    program.setUniform("uHist", 2);
    program.setUniform("uStill", 3);
    program.setUniform("uTexel", fuhgl::math::Vec2{1.f / size, 1.f / size});
    program.setUniform("uMovingAlpha", 0.75f);
    fullscreen.bind();

    const auto resolve = [&](float currentWeight) {
        currentTexture.bind(g::GL_TEXTURE0);
        motionTexture.bind(g::GL_TEXTURE0 + 1);
        historyTexture.bind(g::GL_TEXTURE0 + 2);
        stillTexture.bind(g::GL_TEXTURE0 + 3);
        program.setUniform("uAlpha", currentWeight);
        g::drawArrays(g::Primitive::Triangles, 0, 3);
        Pixel result{};
        g::readPixels(1, 1, 1, 1, g::GL_RGBA, g::GL_UNSIGNED_BYTE, result.data());
        return result;
    };
    const auto matches = [](const Pixel& actual, const Pixel& expected) {
        for (int c = 0; c < 4; ++c)
            if (std::abs(static_cast<int>(actual[c]) - static_cast<int>(expected[c])) > 1) return false;
        return true;
    };
    expect(matches(resolve(0.f), {224, 32, 240, 255}), "TAA retains full neighbourhood extrema");
    expect(matches(resolve(0.25f), {184, 56, 228, 255}), "TAA clamps then blends the single history");
    expect(matches(resolve(1.f), {64, 128, 192, 255}), "TAA reset uses only the current frame");

    // A moving neighbour also marks the outline: larger current-frame weight.
    pixelAt(still, 8, {0, 0, 0, 0});
    stillTexture.bind(g::GL_TEXTURE0 + 3);
    stillTexture.setSubImage2D(0, 0, 0, size, size, g::GL_RGBA, g::GL_UNSIGNED_BYTE, still.data());
    expect(matches(resolve(0.25f), {104, 104, 204, 255}), "TAA moving outline uses the larger current weight");
    fuhgl::VertexArray::unbind();
    fuhgl::Framebuffer::unbind();
    g::functions().glUseProgram(0);
    g::activeTexture(g::GL_TEXTURE0);
    expect(g::functions().glGetError() == g::GL_NO_ERROR, "TAA resolve leaves no GL error");
}

} // namespace

int main() {
    using namespace fuhglgraphics::render;
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("gl_smoke_temporal", 64, 64) || !fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_temporal: no GL >= 3.3 context - SKIP\n");
        return kSkip;
    }
    checkTaaResolve();
    const int W = 160, H = 90;

    fuhgl::render::Mesh box;
    fuhgl::render::shapes::box(box, {1.f, 1.f, 1.f}, {1.f, 1.f, 1.f});
    fuhgl::render::Material red = fuhgl::render::materials::pbr({0.9f, 0.1f, 0.1f}, 0.f, 0.6f);
    fuhgl::render::Material green = fuhgl::render::materials::pbr({0.1f, 0.9f, 0.1f}, 0.f, 0.6f);
    fuhgl::FirstPersonCamera cam;
    fuhgl::render::SceneView scene;
    scene.camera = &cam;
    scene.width = W;
    scene.height = H;
    scene.aspect = static_cast<float>(W) / H;
    scene.lights = {fuhgl::render::Light::directional({0.3f, -1.f, -0.5f}, {1.f, 1.f, 1.f}, 2.f)};

    auto grab = [&](DeferredRenderer& r) {
        std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4, 0);
        r.output().bind();
        fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        fuhgl::Framebuffer::unbind();
        return px;
    };
    auto meanDiff = [](const std::vector<unsigned char>& a, const std::vector<unsigned char>& b) {
        double sum = 0;
        for (std::size_t i = 0; i < a.size(); ++i) sum += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
        return sum / static_cast<double>(a.size());
    };
    auto poseA = [&] { // red box in front of the camera at the origin
        cam.position = {0.f, 0.f, 4.f};
        scene.items = {{&box, &red, fuhgl::math::Mat4{}}};
    };
    auto poseB = [&] { // far away: green box seen from 400 units away on the x axis
        cam.position = {400.f, 0.f, 4.f};
        scene.items = {{&box, &green, fuhgl::math::translate({400.f, 0.f, 0.f})}};
    };

    DeferredRenderer r;
    if (!r.create(W, H, 0)) return 1;
    poseA();
    for (int i = 0; i < 8; ++i) r.render(scene);
    expect(r.temporal().valid() && r.temporal().frameIndex() == 8, "TAA accumulates history on a static camera");
    expect(r.temporal().resetCount(TemporalReset::CameraCut) == 0, "no cut while the camera is static");

    // fresh reference: first frame of a new renderer at pose B
    DeferredRenderer fresh;
    if (!fresh.create(W, H, 0)) return 1;
    poseB();
    fresh.render(scene);
    const auto freshB = grab(fresh);

    // teleport with detection on: history dropped, first frame == fresh first frame
    r.render(scene);
    const auto cutB = grab(r);
    expect(r.temporal().resetCount(TemporalReset::CameraCut) == 1 && r.temporal().lastReset() == TemporalReset::CameraCut,
           "teleport detected as camera cut");
    expect(r.temporal().frameIndex() == 1, "history restarted at the cut");
    const double d = meanDiff(cutB, freshB);
    std::fprintf(stderr, "gl_smoke_temporal: after the cut vs fresh renderer: mean diff %.4f\n", d);
    expect(d < 0.01, "first frame after the cut equals a fresh first frame (no ghosting)");

    // same teleport with detection off: the old image ghosts in
    DeferredRenderer ghost;
    if (!ghost.create(W, H, 0)) return 1;
    ghost.temporalConfig.detectCuts = false;
    poseA();
    for (int i = 0; i < 8; ++i) ghost.render(scene);
    poseB();
    ghost.render(scene);
    const auto ghostB = grab(ghost);
    const double dg = meanDiff(ghostB, freshB);
    std::fprintf(stderr, "gl_smoke_temporal: detection off vs fresh: mean diff %.4f (ghosting)\n", dg);
    expect(ghost.temporal().resetCount(TemporalReset::CameraCut) == 0, "no cut counted with detection off");
    expect(dg > d + 0.05, "without cut detection the previous image bleeds into the new frame");

    // a striped figure in front of a following camera: the ground runs through below, the figure keeps its place in
    // the picture. As a mover it looks as if everything stood still, else its own stripes and the ground mix in.
    {
        const int bars = 9;
        std::vector<const void*> keys;
        int who[bars] = {};
        for (int& w : who) keys.push_back(&w);
        keys.resize(bars + 37, nullptr);
        const auto centre = [&](bool told, float step) {
            DeferredRenderer d;
            std::vector<unsigned char> cut;
            if (!d.create(W, H, 0)) return cut;
            if (told) d.setMovers(&keys);
            for (int n = 0; n <= 24; ++n) {
                const float x = 1.f + static_cast<float>(n - 24) * step;
                cam.position = {x, 0.f, 6.f};
                scene.items.clear();
                for (int i = 0; i < bars; ++i)
                    scene.items.push_back({&box, i % 2 ? &green : &red, fuhgl::math::translate({x + static_cast<float>(i - bars / 2) * 0.24f, 0.f, 0.f}) * fuhgl::math::scale({0.24f, 2.f, 0.2f})});
                for (int i = -12; i <= 24; ++i)
                    scene.items.push_back({&box, i % 2 ? &green : &red, fuhgl::math::translate({static_cast<float>(i) * 0.5f, 0.f, -3.f}) * fuhgl::math::scale({0.5f, 4.f, 0.1f})});
                d.render(scene);
            }
            const auto px = grab(d);
            for (int y = H / 2 - 8; y < H / 2 + 8; ++y)
                for (int x = W / 2 - 8; x < W / 2 + 8; ++x)
                    for (int c = 0; c < 3; ++c) cut.push_back(px[static_cast<std::size_t>((y * W + x) * 4 + c)]);
            return cut;
        };
        const auto still = centre(false, 0.f);
        const double blind = meanDiff(centre(false, 0.07f), still), told = meanDiff(centre(true, 0.07f), still);
        std::fprintf(stderr, "gl_smoke_temporal: walking figure, off by %.3f as scenery, %.3f as a mover\n", blind, told);
        expect(told < blind * 0.6, "a mover keeps its own picture");
    }

    // manual reset + resize are counted
    r.resetTemporalHistory();
    expect(r.temporal().resetCount(TemporalReset::Manual) == 1 && !r.temporal().valid(), "manual reset");
    r.render(scene);
    r.resize(W + 8, H + 4);
    expect(r.temporal().resetCount(TemporalReset::Resize) >= 1 && !r.temporal().valid(), "resize drops the history");

    if (failures) return 1;
    std::fprintf(stderr, "gl_smoke_temporal: ok\n");
    return 0;
}
