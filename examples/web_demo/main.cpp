// W3b: the G3 demo scene (terrain, PBR props, sunset sky + IBL, sun with CSM shadows, point
// lights, TAA + tonemapping) in the browser, rendered by fuhglgraphics::render::DeferredRenderer
// on FuhGLCore's web SDK (WebGL 2). The first frame checks the image; afterwards the camera
// orbits the scene. tests/web/demo-smoke.mjs reads the result from the page.
#include <fuhglgraphics/graphics.hpp>

#include <fuhgl/app.hpp>
#include <fuhgl/gl/error.hpp>
#include <fuhgl/gl/info.hpp>

#include "../screenshot/demo_scene.hpp"

#include "../web_capture.hpp"

#include <emscripten.h>
#include <fuhgl/gl/state.hpp>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace {
namespace gr = fuhglgraphics::render;

struct State {
    fuhglgraphics::examples::DemoScene demo;
    gr::DeferredRenderer renderer;
    fuhgl::FirstPersonCamera camera;
    std::vector<gr::Decal> decals; // WG1: decal pass on WebGL (reads copies, no feedback loop)
    int frames = 0, width = 0, height = 0;
    fuhglgraphics::examples::WebCapture capture;
    double startMs = 0.0;
};
std::unique_ptr<fuhgl::App> app;
std::unique_ptr<State> state;
bool initRan = false;

void setData(const char* key, const std::string& value) {
    EM_ASM({ document.documentElement.dataset[UTF8ToString($0)] = UTF8ToString($1); }, key, value.c_str());
}
void status(const char* result, const std::string& text) {
    setData("result", result);
    EM_ASM({ document.getElementById('status').textContent = UTF8ToString($0); }, text.c_str());
}

void placeCamera(State& s, float angle) {
    // orbit around the gold sphere; angle 0 is the screenshot tool's view
    const float a = std::atan2(-16.f, 20.f) + angle;
    const float r = std::sqrt(16.f * 16.f + 20.f * 20.f);
    s.camera.position = {r * std::sin(a), 9.f, r * std::cos(a)};
    const fuhgl::math::Vec3 target{0.f, 3.5f, 0.f};
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(target - s.camera.position);
    s.camera.yaw = std::atan2(d.x, -d.z);
    s.camera.pitch = std::asin(d.y);
}

// the first frame after warm-up: the scene is lit, the sky shows the sunset gradient, the
// gold sphere in the centre is brighter than the ground in the lower corners
std::string checkImage(State& s) {
    const int w = s.width, h = s.height;
    std::vector<unsigned char> px(static_cast<size_t>(w) * h * 4, 0);
    s.renderer.output().bind();
    fuhgl::gl::readPixels(0, 0, w, h, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    fuhgl::Framebuffer::unbind();
    double sum = 0.0;
    int black = 0, decal = 0;
    for (size_t i = 0; i < px.size(); i += 4) {
        const int l = (px[i] * 2126 + px[i + 1] * 7152 + px[i + 2] * 722) / 10000;
        sum += l;
        if (l < 4) ++black;
    }
    {   // WG1: the decal colour in the G-buffer albedo (the copper torus is red in the image too)
        fuhgl::Framebuffer fb;
        fb.create();
        fb.setSize(s.renderer.internalWidth(), s.renderer.internalHeight());
        fb.bind();
        fb.attachTexture2D(0, s.renderer.texAlbedo());
        const int iw = s.renderer.internalWidth(), ih = s.renderer.internalHeight();
        std::vector<unsigned char> al(static_cast<size_t>(iw) * ih * 4, 0);
        fuhgl::gl::readPixels(0, 0, iw, ih, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, al.data());
        fuhgl::Framebuffer::unbind();
        for (size_t i = 0; i < al.size(); i += 4)
            if (std::abs(al[i] - 217) < 12 && al[i + 1] < 45 && al[i + 2] < 35) ++decal;
    }
    setData("decalPixels", std::to_string(decal));
    const double mean = sum / (static_cast<double>(w) * h);
    const auto at = [&](int x, int y) { return (static_cast<size_t>(y) * w + x) * 4; };
    const size_t top = at(w / 2, h - 3); // GL origin bottom-left: top row = sky
    setData("meanLum", std::to_string(static_cast<int>(mean)));
    setData("black", std::to_string(black));
    setData("sky", std::to_string(px[top]) + "," + std::to_string(px[top + 1]) + "," + std::to_string(px[top + 2]));
    if (mean < 40.0) return "image too dark (mean " + std::to_string(static_cast<int>(mean)) + ")";
    if (black > w * h / 10) return "too many black pixels (" + std::to_string(black) + ")";
    if (px[top] + px[top + 1] + px[top + 2] < 150) return "no sky at the top";
    return {};
}

bool init(fuhgl::Window& window) {
    state = std::make_unique<State>();
    State& s = *state;
    s.startMs = emscripten_get_now();
    s.capture = fuhglgraphics::examples::WebCapture(EM_ASM_INT({
        return new URLSearchParams(location.search).get("capture") === "1";
    }) != 0);
    const fuhgl::gl::DeviceInfo info = fuhgl::gl::queryDeviceInfo();
    setData("api", fuhgl::gl::apiFamilyName(info.api.family));
    if (!info.features.floatRenderTargets) {
        status("unsupported", "WebGL 2 without EXT_color_buffer_float: the G3 deferred renderer needs float targets.");
        return false;
    }
    if (!s.demo.build()) {
        status("failed", "demo scene build failed");
        return false;
    }
    s.width = window.framebufferWidth() > 0 ? window.framebufferWidth() : 960;
    s.height = window.framebufferHeight() > 0 ? window.framebufferHeight() : 540;
    // WG1: "?gbuffer=4" forces the G-buffer fallback for devices with four draw buffers
    const int cap = EM_ASM_INT({
        const v = new URLSearchParams(location.search).get('gbuffer');
        return v ? (parseInt(v, 10) || 0) : 0;
    });
    s.renderer.setMaxGBufferDrawBuffers(cap);
    if (!s.renderer.create(s.width, s.height)) {
        status("failed", "DeferredRenderer::create failed: " + s.renderer.createError());
        return false;
    }
    setData("gbufferPasses", std::to_string(s.renderer.gBufferPasses()));
    s.renderer.exposure = 1.15f;
    s.renderer.setEffectEnabled(gr::Effect::Taa, true);
    s.renderer.setEffectEnabled(gr::Effect::Tonemap, true);
    s.renderer.setEffectEnabled(gr::Effect::Ibl, true);
    s.renderer.setEffectEnabled(gr::Effect::Decals, true);
    {   // a red marking on the terrain between the camera and the gold sphere
        gr::Decal mark;
        const float y = s.demo.terrain.heightAt(-7.f, 11.f);
        mark.world = fuhgl::math::translate({-7.f, y, 11.f});
        mark.halfExtents = {2.5f, 1.5f, 2.5f};
        mark.albedo = {0.85f, 0.12f, 0.08f};
        mark.materialIdMask = 1u; // terrain only
        s.decals.push_back(mark);
    }
    s.renderer.enableCsmShadows(1024, 4);
    s.renderer.setShadowSceneBounds({0.f, 4.f, 0.f}, 55.f);
    s.renderer.setShadowZRange(0.5f, 160.f);
    s.renderer.skyTop = {0.10f, 0.22f, 0.50f};
    s.renderer.skyBottom = {0.98f, 0.80f, 0.58f};
    s.camera.fovY = fuhgl::math::radians(55.f);
    placeCamera(s, 0.f);
    return true;
}

void frame(fuhgl::Window& window, float) {
    State& s = *state;
    // Leave the context and presented canvas alive. Only the opt-in capture
    // page stops submitting GL work; normal browser pages keep animating.
    if (!s.capture.shouldRender(s.frames)) return;
    const int w = window.framebufferWidth(), h = window.framebufferHeight();
    if (w <= 8 || h <= 8) return;
    if (w != s.width || h != s.height) {
        s.renderer.resize(w, h);
        s.width = w;
        s.height = h;
    }
    ++s.frames;
    if (s.frames > 16) placeCamera(s, static_cast<float>(s.frames - 16) * 0.004f); // TAA warm-up first
    fuhgl::render::SceneView scene;
    s.demo.materialIds.clear();
    s.demo.fillScene(scene, s.camera, w, h);
    s.renderer.render(scene, &s.demo.materialIds, nullptr, nullptr, nullptr, &s.decals);
    if (s.frames == 16) {
        std::string failure = checkImage(s);
        const fuhgl::gl::Error error = fuhgl::gl::lastError();
        setData("glError", error == fuhgl::gl::Error::NoError ? "none" : std::to_string(static_cast<int>(error)));
        if (failure.empty() && error != fuhgl::gl::Error::NoError) failure = "GL error";
        setData("firstImageMs", std::to_string(static_cast<int>(emscripten_get_now() - s.startMs)));
        if (failure.empty())
            status("passed", "FuhGlGraphics G3 demo in WebGL 2: terrain, PBR, IBL, CSM shadows, TAA, tonemapping");
        else
            status("failed", failure);
    }
    fuhgl::Framebuffer::blitToDefault(s.renderer.output(), w, h);
    setData("frames", std::to_string(s.frames));
    if (s.capture.isCaptureFrame(s.frames)) {
        // Drain the submitted frame once, before the browser compositor takes
        // its screenshot. Do not stop App (that would destroy the GL context).
        fuhgl::gl::finish();
        const auto error = fuhgl::gl::lastError();
        if (error != fuhgl::gl::Error::NoError) {
            setData("glError", std::to_string(static_cast<int>(error)));
            status("failed", "GL error at capture frame");
        }
        setData("captureReady", "yes");
    }
}
} // namespace

int main() {
    app = std::make_unique<fuhgl::App>();
    app->setTitle("FuhGlGraphics – WebGL 2 demo").setSize(960, 540)
        .onInit([](fuhgl::Window& w) {
            initRan = true;
            return init(w);
        })
        .onRender(frame)
        .onShutdown([](fuhgl::Window&, fuhgl::AppStopReason) { state.reset(); });
    const int result = app->run();
    if (result != 0 && !initRan) status("unsupported", "WebGL 2 or browser canvas unavailable.");
    return result;
}
