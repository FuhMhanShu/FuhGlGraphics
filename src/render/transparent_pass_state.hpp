#pragma once

#include <fuhgl/gl/state.hpp>

namespace fuhglgraphics::render::detail {
// Core's typed state helpers do not currently expose these two query enums.
constexpr fuhgl::gl::GLenum kDepthWriteMask = 0x0B72;
constexpr fuhgl::gl::GLenum kDepthFunc = 0x0B74;

/// Preserve just the GL state changed by this pass, including separate RGB/alpha
/// blend equations and factors. The framebuffer, viewport and textures are untouched.
class ScopedTransparentPass {
public:
    ScopedTransparentPass() {
        using namespace fuhgl::gl;
        auto& api = functions();
        depthTest_ = isEnabled(Cap::DepthTest);
        blend_ = isEnabled(Cap::Blend);
        cull_ = isEnabled(Cap::CullFace);
        api.glGetIntegerv(kDepthWriteMask, &depthWrite_);
        api.glGetIntegerv(kDepthFunc, &depthCompare_);
        api.glGetIntegerv(GL_BLEND_SRC_RGB, &sourceRgb_);
        api.glGetIntegerv(GL_BLEND_DST_RGB, &destinationRgb_);
        api.glGetIntegerv(GL_BLEND_SRC_ALPHA, &sourceAlpha_);
        api.glGetIntegerv(GL_BLEND_DST_ALPHA, &destinationAlpha_);
        api.glGetIntegerv(GL_BLEND_EQUATION_RGB, &equationRgb_);
        api.glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &equationAlpha_);
        api.glGetIntegerv(GL_CURRENT_PROGRAM, &program_);
        api.glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao_);
        api.glGetIntegerv(0x8894u, &arrayBuffer_); // GL_ARRAY_BUFFER_BINDING
        enable(Cap::DepthTest);
        depthFunc(CompareFunc::LessEqual);
        depthMask(false);
        disable(Cap::CullFace);
        enable(Cap::Blend);
        blendEquation(BlendEquation::FuncAdd);
    }

    ~ScopedTransparentPass() {
        using namespace fuhgl::gl;
        auto& api = functions();
        depthMask(depthWrite_ != 0);
        api.glDepthFunc(static_cast<GLenum>(depthCompare_));
        api.glBlendFuncSeparate(static_cast<GLenum>(sourceRgb_), static_cast<GLenum>(destinationRgb_),
                                static_cast<GLenum>(sourceAlpha_), static_cast<GLenum>(destinationAlpha_));
        api.glBlendEquationSeparate(static_cast<GLenum>(equationRgb_), static_cast<GLenum>(equationAlpha_));
        restore(Cap::DepthTest, depthTest_);
        restore(Cap::Blend, blend_);
        restore(Cap::CullFace, cull_);
        api.glUseProgram(static_cast<GLuint>(program_));
        api.glBindVertexArray(static_cast<GLuint>(vao_));
        api.glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(arrayBuffer_));
    }
    ScopedTransparentPass(const ScopedTransparentPass&) = delete;
    ScopedTransparentPass& operator=(const ScopedTransparentPass&) = delete;
private:
    static void restore(fuhgl::gl::Cap cap, bool enabled) {
        if (enabled) fuhgl::gl::enable(cap);
        else fuhgl::gl::disable(cap);
    }
    bool depthTest_ = false, blend_ = false, cull_ = false;
    fuhgl::gl::GLint depthWrite_ = 0, depthCompare_ = 0;
    fuhgl::gl::GLint sourceRgb_ = 0, destinationRgb_ = 0, sourceAlpha_ = 0, destinationAlpha_ = 0;
    fuhgl::gl::GLint equationRgb_ = 0, equationAlpha_ = 0, program_ = 0, vao_ = 0, arrayBuffer_ = 0;
};
} // namespace fuhglgraphics::render::detail

