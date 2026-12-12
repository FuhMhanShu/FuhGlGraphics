// PI-3 (Raspberry Pi port): every embedded `#version 330 core` vertex/fragment shader is compiled
// headless as GLSL 3.30 (must pass), 1.40 and 3.10 es (must pass too). There is no
// Low-Tier renderer yet, so the Low-Tier set is simply every shader that compiles on its own.
// Compute and `#version 430` shaders are never converted and stay GL >= 4.3.
// Conversion itself is FuhGLCore's gl::makeGlslVariant() via Shader::compile(); includes are
// resolved by ShaderLibrary::preprocess() first. Skips (77) without a GL context.

#include <fuhglgraphics/shader/embedded_shaders.hpp>
#include <fuhglgraphics/shader/shader_library.hpp>

#include <fuhgl/fuhgl.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace {

namespace sh = fuhglgraphics::shader;
using fuhgl::gl::GlslTarget;

// `#version 430` vertex/fragment sources: need GL >= 4.3 (SSBO skinning, fullscreen helper of the
// SSS pass, P7 voxelization with image stores) and keep their fallbacks below that
// (gpu_skinner.cpp; effects.hpp effectSupported() turns Effect::VoxelGi off below 4.3).
// Listed so that a new 430 shader is noticed in review.
const std::set<std::string> kGl43Only = {
    "character/skin.vert", "character/ssss_fullscreen.vert", "deferred/gbuffer_skin.vert",
    "deferred/voxelize.vert",
};

// Pieces that are not compilable on their own: `*_body.*` files are #included into programs the
// renderer assembles in C++ (deferred_renderer.cpp adds material/block.glsl, lighting and ssr).
// Programs assembled there (gbuffer, lighting, ssr, ...) are covered by FuhGLCore's forced-target
// suite run and by running the renderer smoke tests with FUHGL_GLSL_TARGET, not by this test.
bool isFragmentOfProgram(const std::string& name) { return name.find("_body.") != std::string::npos; }

int g_failures = 0;
void expect(bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "  [FAIL] %s\n", what.c_str());
        ++g_failures;
    }
}

bool endsWith(const std::string& s, const char* suffix) {
    const std::size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

std::string firstLine(const std::string& s) {
    std::size_t b = 0;
    while (b < s.size() && (s[b] == '\n' || s[b] == ' ' || s[b] == '\t' || s[b] == '\r')) ++b;
    const std::size_t e = s.find('\n', b);
    std::string line = s.substr(b, e == std::string::npos ? std::string::npos : e - b);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    return line;
}

// compile one preprocessed stage under `target`; returns the info log on failure ("" = ok)
bool compileAs(GlslTarget target, fuhgl::Shader::Type type, const std::string& text, std::string& log) {
    fuhgl::gl::setGlslTargetOverride(target);
    fuhgl::Shader s(type);
    const bool ok = s.compile(text.c_str());
    log = ok ? std::string() : s.infoLog();
    return ok;
}

} // namespace

int main() {
    if (!std::getenv("FUHGL_BACKEND")) {
#ifdef _WIN32
        _putenv_s("FUHGL_BACKEND", "surfaceless");
#else
        setenv("FUHGL_BACKEND", "surfaceless", 0);
#endif
    }
    fuhgl::Window window;
    if (!window.create("gl_smoke_shader_variants", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_shader_variants: no GL context — SKIP\n");
        return 77;
    }
    const auto ver = fuhgl::gl::version();
    if (!ver.atLeast(4, 3)) {
        // ES 3.1 shaders and the 430 set need a 4.3+ context; the CI llvmpipe context has 4.5
        std::fprintf(stderr, "gl_smoke_shader_variants: context %d.%d below GL 4.3 — SKIP\n", ver.major, ver.minor);
        return 77;
    }

    sh::ShaderLibrary lib;
    std::size_t count = 0;
    const sh::EmbeddedShader* all = sh::embeddedShaders(&count);
    for (std::size_t i = 0; i < count; ++i) lib.addSource(all[i].name, all[i].text);

    int n330 = 0, n140 = 0, n310 = 0, nNeedsRenderer = 0;
    std::set<std::string> seen430;
        for (std::size_t i = 0; i < count; ++i) {
        const std::string name = all[i].name;
        const bool vert = endsWith(name, ".vert"), frag = endsWith(name, ".frag");
        if (!vert && !frag) continue; // .comp / .glsl include files
        if (isFragmentOfProgram(name)) { ++nNeedsRenderer; continue; }
        const fuhgl::Shader::Type type = vert ? fuhgl::Shader::Type::Vertex : fuhgl::Shader::Type::Fragment;
        const sh::PreprocessResult pp = lib.preprocess(lib.source(name), name, {});
        if (!pp.ok) { ++nNeedsRenderer; std::fprintf(stderr, "  info: %s needs sources added by the renderer (%s)\n", name.c_str(), pp.error.c_str()); continue; }

        if (firstLine(pp.text) != "#version 330 core") {
            seen430.insert(name);
            continue;
        }
        std::string log;
        const bool ok330 = compileAs(GlslTarget::Glsl330, type, pp.text, log);
        expect(ok330, name + " (330): " + log);
        if (!ok330) continue;
        n330 += ok330;
        const bool ok140 = compileAs(GlslTarget::Glsl140, type, pp.text, log);
        const std::string log140 = log;
        const bool ok310 = compileAs(GlslTarget::Glsl310Es, type, pp.text, log);
        const std::string log310 = log;
        if (!ok310) std::fprintf(stderr, "  [310es] %s: %s\n", name.c_str(), log310.c_str());
        n140 += ok140;
        n310 += ok310;
        expect(ok140, name + " (1.40): " + log140);
        expect(ok310, name + " (3.10 es): " + log310);
    }
    fuhgl::gl::setGlslTargetOverride(std::nullopt);

    expect(seen430 == kGl43Only, "set of #version 430 vertex/fragment shaders changed (update kGl43Only and its CPU fallback)");

    std::fprintf(stderr, "gl_smoke_shader_variants: 330 ok=%d, 1.40 ok=%d, 3.10 es ok=%d, assembled by renderer (not covered here)=%d, 430-only=%zu\n",
                 n330, n140, n310, nNeedsRenderer, seen430.size());
    expect(n330 >= 20, "fewer standalone 330 shaders than expected: the embedded set changed");
    std::fprintf(stderr, "gl_smoke_shader_variants: %s\n", g_failures ? "FAILED" : "OK");
    return g_failures ? 1 : 0;
}
