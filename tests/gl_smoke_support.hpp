#pragma once
// WG2a: helpers that let the gl_smoke tests run unchanged natively and in the browser
// (tests/web_gl_smoke, tests/web/gl-smoke-suite.mjs).

#include <fuhglgraphics/render/effects.hpp>

#include <fuhgl/fuhgl.hpp>

#include <cstddef>
#include <cstring>
#include <vector>

namespace fuhglgraphics::test {

/// @brief True when the current context runs the G3 shaders (desktop GL >= 3.3, GLES 3.0+,
/// WebGL 2). `gl::version()` reports 0.0 on GLES/WebGL, so this asks the effect mapping, which
/// counts GLES 3.0+ / WebGL 2 as GL 3.3 (FuhGLCore converts the GLSL 330 shaders to ES 3.00).
inline bool glAtLeast33() {
    int major = 0, minor = 0;
    render::effectGlLevel(major, minor);
    return major > 3 || (major == 3 && minor >= 3);
}

/// @brief True on GLES / WebGL 2 (FuhGLCore's API family; desktop GL otherwise).
inline bool isGles() {
#if defined(FUHGL_GL_API_FAMILY_W2A)
    return fuhgl::gl::api().es();
#else
    return false;
#endif
}

/// @brief Reads level 0 of a 2D colour texture into `out` (tightly packed rows, bottom row first,
/// like glGetTexImage). `format` is GL_RED/GL_RG/GL_RGB/GL_RGBA, `type` GL_UNSIGNED_BYTE or
/// GL_FLOAT. Desktop GL uses glGetTexImage; GLES/WebGL (no glGetTexImage) attach the texture to a
/// temporary framebuffer and read RGBA with glReadPixels, then keep the requested channels.
/// Float readback there needs a float-renderable texture (EXT_color_buffer_float).
inline void readTexture(const fuhgl::Texture& tex, fuhgl::gl::GLenum format, fuhgl::gl::GLenum type, void* out) {
    namespace g = fuhgl::gl;
    auto& f = g::functions();
    if (f.glGetTexImage) {
        g::activeTexture(g::GL_TEXTURE0);
        f.glBindTexture(g::GL_TEXTURE_2D, tex.id());
        g::getTexImage(g::GL_TEXTURE_2D, 0, format, type, out);
        return;
    }
    const int w = tex.width(), h = tex.height();
    if (w <= 0 || h <= 0) return;
    const int channels = format == g::GL_RED ? 1 : format == g::GL_RG ? 2 : format == g::GL_RGB ? 3 : 4;
    // float targets (RGBA16F, RG16F, R11F_G11F_B10F, ...) read back as GL_FLOAT only; a byte
    // request is converted like glGetTexImage does (clamp to [0, 1], scale to 255)
    const g::GLint ifmt = tex.internalFormat();
    const bool floatTex = ifmt == 0x881A /*RGBA16F*/ || ifmt == 0x8814 /*RGBA32F*/ || ifmt == 0x822F /*RG16F*/ ||
                          ifmt == 0x8230 /*RG32F*/ || ifmt == 0x822D /*R16F*/ || ifmt == 0x822E /*R32F*/ ||
                          ifmt == 0x8C3A /*R11F_G11F_B10F*/ || ifmt == 0x881B /*RGB16F*/;
    const g::GLenum readType = floatTex ? g::GL_FLOAT : type;
    const std::size_t comp = type == g::GL_FLOAT ? sizeof(float) : 1;
    const std::size_t readComp = readType == g::GL_FLOAT ? sizeof(float) : 1;
    g::GLint prevRead = 0;
    f.glGetIntegerv(0x8CAA /*GL_READ_FRAMEBUFFER_BINDING*/, &prevRead);
    g::GLuint fbo = 0;
    f.glGenFramebuffers(1, &fbo);
    f.glBindFramebuffer(g::GL_READ_FRAMEBUFFER, fbo);
    f.glFramebufferTexture2D(g::GL_READ_FRAMEBUFFER, g::GL_COLOR_ATTACHMENT0, g::GL_TEXTURE_2D, tex.id(), 0);
    f.glReadBuffer(g::GL_COLOR_ATTACHMENT0);
    std::vector<unsigned char> rgba(static_cast<std::size_t>(w) * h * 4 * readComp, 0);
    f.glPixelStorei(0x0D05 /*GL_PACK_ALIGNMENT*/, 1);
    f.glReadPixels(0, 0, w, h, g::GL_RGBA, readType, rgba.data());
    f.glBindFramebuffer(g::GL_READ_FRAMEBUFFER, static_cast<g::GLuint>(prevRead));
    f.glDeleteFramebuffers(1, &fbo);
    auto* dst = static_cast<unsigned char*>(out);
    const std::size_t n = static_cast<std::size_t>(w) * h;
    if (readType == type) {
        for (std::size_t i = 0; i < n; ++i)
            std::memcpy(dst + i * channels * comp, rgba.data() + i * 4 * comp, channels * comp);
        return;
    }
    const float* src = reinterpret_cast<const float*>(rgba.data()); // float texture, byte request
    for (std::size_t i = 0; i < n; ++i)
        for (int c = 0; c < channels; ++c) {
            const float v = src[i * 4 + c];
            dst[i * channels + c] = static_cast<unsigned char>((v < 0.f ? 0.f : v > 1.f ? 1.f : v) * 255.f + 0.5f);
        }
}

} // namespace fuhglgraphics::test
