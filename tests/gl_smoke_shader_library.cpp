// Headless smoke test (label "gl_context") for the Milestone B1 shader library: the
// DeferredRenderer builds all programs through it, a resize reuses them (no build), compiler
// errors are mapped to the included file:line, the on-disk program-binary cache is hit by a
// fresh library (and a corrupted entry falls back to compiling), and hot reload picks up an
// edited override file — a broken edit keeps the previous programs. Skips (77) without GL 3.3.

#include <fuhglgraphics/assets/asset_database.hpp>
#include "gl_smoke_support.hpp"
#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/shader/shader_library.hpp>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <fuhglgraphics/render/render_graph_info.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <array>
#include <cstdio>
#include <cstring>
#include <iterator>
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
    if (!window.create("gl_smoke_shader_library", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_shader_library: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_shader_library: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

int failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "gl_smoke_shader_library: FAIL %s\n", what);
        ++failures;
    }
}

} // namespace

int main() {
    using namespace fuhglgraphics::render;
    namespace sh = fuhglgraphics::shader;
    namespace fs = std::filesystem;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;
    const fs::path tmp = fs::temp_directory_path() / "fgg_gl_shader_lib";
    std::error_code ec;
    fs::remove_all(tmp, ec);

    // --- renderer on its own library ---
    sh::ShaderLibrary lib;
    const int W = 160, H = 90;
    DeferredRenderer renderer;
    renderer.setShaderLibrary(&lib);
    if (!renderer.create(W, H, 0)) return 1;
    fuhgl::render::Mesh box;
    fuhgl::render::shapes::box(box, {0.8f, 0.8f, 0.8f}, {0.9f, 0.4f, 0.2f});
    fuhgl::render::Material mat = fuhgl::render::materials::pbr({0.9f, 0.35f, 0.15f}, 0.1f, 0.4f);
    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 0.5f, 3.f};
    fuhgl::render::SceneView scene;
    scene.camera = &cam;
    scene.width = W;
    scene.height = H;
    scene.aspect = static_cast<float>(W) / H;
    scene.items.push_back({&box, &mat, fuhgl::math::Mat4{}});
    scene.lights.push_back(fuhgl::render::Light::directional({-0.4f, -1.f, -0.3f}, {1.f, 1.f, 1.f}, 3.f));
    renderer.setEffectEnabled(Effect::Taa, false);
    auto centre = [&]() {
        renderer.render(scene);
        unsigned char px[4] = {0, 0, 0, 0};
        renderer.output().bind();
        fuhgl::gl::readPixels(W / 2, H / 2, 1, 1, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px);
        fuhgl::Framebuffer::unbind();
        return std::array<int, 3>{px[0], px[1], px[2]};
    };
    const auto base = centre();
    const sh::ShaderStats s0 = lib.stats();
    std::fprintf(stderr, "gl_smoke_shader_library: %u programs built (%u compiled, %.1f ms), binaries %s, %zu sources\n",
                 s0.builds, s0.compiles, s0.compileMs, lib.binariesSupported() ? "on" : "off", lib.sourceNames().size());
    expect(s0.builds >= 23 && s0.failures == 0, "all renderer programs built");
    expect(lib.hasSource("deferred/lighting/pbr.glsl") && lib.hasSource("fuhgl/shadow_kit_funcs.glsl"), "sources registered");
    const std::vector<std::string> deps = lib.dependenciesOf("lighting");
    expect(deps.size() == 17, "lighting = fullscreen.vert + composer + 15 includes"); // + P6 hair_cloth, P7 voxel_gi

    // --- resize reuses the programs (no build), image unchanged ---
    renderer.resize(W + 32, H);
    renderer.resize(W, H);
    expect(lib.stats().builds == s0.builds, "resize: no program rebuilt");
    expect(centre() == base, "same image after resize");

    // --- mapped compiler errors ---
    lib.addSource("t/inc.glsl", "float f() {\n    return undefinedThing;\n}\n");
    lib.addSource("t/main.frag", "#version 330 core\n#include \"inc.glsl\"\nout vec4 c;\nvoid main() { c = vec4(f()); }\n");
    {
        fuhgl::Program p;
        p.create();
        sh::ProgramDesc d;
        d.name = "broken";
        d.stages.push_back({sh::Stage::Vertex, lib.source("deferred/fullscreen.vert"), "deferred/fullscreen.vert"});
        d.stages.push_back({sh::Stage::Fragment, lib.source("t/main.frag"), "t/main.frag"});
        std::string log;
        expect(!lib.build(p, d, &log), "broken program fails");
        std::fprintf(stderr, "gl_smoke_shader_library: mapped error: %s\n", log.c_str());
        expect(log.find("t/inc.glsl:2") != std::string::npos, "error mapped to t/inc.glsl:2");
    }

    // --- on-disk binary cache: a fresh library hits it, a corrupted entry recompiles ---
    if (lib.binariesSupported()) {
        auto buildCopy = [&](sh::ShaderLibrary& l) {
            l.addSource("t/ok.frag", "#version 330 core\nout vec4 c;\nvoid main() { c = vec4(0.25); }\n");
            l.addSource("t/fs.vert", lib.source("deferred/fullscreen.vert"));
            fuhgl::Program p;
            p.create();
            sh::ProgramDesc d;
            d.name = "ok";
            d.stages.push_back({sh::Stage::Vertex, l.source("t/fs.vert"), "t/fs.vert"});
            d.stages.push_back({sh::Stage::Fragment, l.source("t/ok.frag"), "t/ok.frag"});
            return l.build(p, d) && p.id() != 0;
        };
        sh::ShaderLibrary a, b, c;
        for (sh::ShaderLibrary* l : {&a, &b, &c}) l->setBinaryCacheDirectory((tmp / "bin").string());
        expect(buildCopy(a) && a.stats().compiles == 1 && a.stats().diskWrites == 1, "first build compiles + writes");
        expect(buildCopy(b) && b.stats().diskHits == 1 && b.stats().compiles == 0, "fresh library: disk hit");
        for (const auto& e : fs::directory_iterator(tmp / "bin")) { // corrupt the payload
            std::fstream f(e.path(), std::ios::in | std::ios::out | std::ios::binary);
            f.seekp(40);
            const char junk[64] = {7};
            f.write(junk, sizeof junk);
        }
        expect(buildCopy(c) && c.stats().compiles == 1, "corrupted binary: recompiled");
    }

    // --- hot reload: export, override, edit, reload; a broken edit keeps the old programs ---
    expect(lib.exportSources((tmp / "src").string()) > 40, "sources exported");
    lib.setSourceDirectory((tmp / "src").string());
    expect(renderer.reloadShaders(), "reload from exported files");
    expect(centre() == base, "exported sources render identically");
    expect(!renderer.reloadShadersIfChanged(), "no change -> no reload");
    const fs::path tonemap = tmp / "src" / "deferred" / "tonemap.frag";
    std::string text;
    {
        std::ifstream in(tonemap);
        text.assign(std::istreambuf_iterator<char>(in), {});
    }
    const std::size_t at = text.rfind("FragColor = vec4(c, 1.0);");
    expect(at != std::string::npos, "tonemap output line found");
    auto writeTonemap = [&](const std::string& t) {
        { std::ofstream(tonemap, std::ios::trunc) << t; }
        // bump the mtime explicitly (coarse filesystem clocks)
        fs::last_write_time(tonemap, fs::last_write_time(tonemap) + std::chrono::seconds(2));
    };
    std::string red = text;
    red.replace(at, std::strlen("FragColor = vec4(c, 1.0);"), "FragColor = vec4(1.0, 0.0, 0.0, 1.0);");
    writeTonemap(red);
    expect(renderer.reloadShadersIfChanged(), "edited tonemap reloaded");
    const auto redPx = centre();
    expect(redPx[0] == 255 && redPx[1] == 0 && redPx[2] == 0, "edit visible (red)");
    std::string broken = text;
    broken.replace(at, std::strlen("FragColor = vec4(c, 1.0);"), "FragColor = vec4(c, oops);");
    writeTonemap(broken);
    expect(!renderer.reloadShadersIfChanged(), "broken edit rejected");
    expect(lib.lastError().find("deferred/tonemap.frag:") != std::string::npos, "error names the edited file");
    expect(centre() == redPx, "previous programs keep rendering");
    writeTonemap(text);
    expect(renderer.reloadShadersIfChanged() && centre() == base, "restored");
    lib.setSourceDirectory("");

    // --- B4: the same hot reload with the sources living in a project asset database ---
    {
        fuhglgraphics::assets::AssetDatabase db;
        expect(db.open(tmp.string(), (tmp / "assetcache").string()), "asset database opens over the exported project");
        db.scan();
        db.importChanged();
        lib.attachAssets(&db, "src/");
        expect(renderer.reloadShaders(), "reload with sources from the database");
        expect(centre() == base, "database sources render identically");
        expect(!renderer.reloadShadersIfChanged(), "database: no change -> no reload");
        std::string dbRed = text;
        dbRed.replace(at, std::strlen("FragColor = vec4(c, 1.0);"), "FragColor = vec4(0.0, 1.0, 0.0, 1.0);");
        { std::ofstream(tonemap, std::ios::trunc) << dbRed; }
        expect(renderer.reloadShadersIfChanged(), "database: edited tonemap detected (rescan + content hash)");
        const auto greenPx = centre();
        expect(greenPx[0] == 0 && greenPx[1] == 255 && greenPx[2] == 0, "database edit visible (green)");
        { std::ofstream(tonemap, std::ios::trunc) << text; }
        expect(renderer.reloadShadersIfChanged() && centre() == base, "database: restored");
        lib.attachAssets(nullptr);
        expect(renderer.reloadShaders() && centre() == base, "detached: embedded sources again");
    }
    fs::remove_all(tmp, ec);

    expect(fuhgl::gl::functions().glGetError() == 0, "no GL error");
    if (failures) return 1;
    std::fprintf(stderr, "gl_smoke_shader_library: PASS\n");
    return 0;
}
