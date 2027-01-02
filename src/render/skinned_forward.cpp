#include "fuhglgraphics/render/skinned_forward.hpp"
#include "fuhglgraphics/shader/embedded_shaders.hpp"

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/state.hpp>

#include <cstdio>

namespace fuhglgraphics::render {

struct SkinnedForwardPass::Impl {
    fuhgl::Program program;
};

SkinnedForwardPass::SkinnedForwardPass() = default;
SkinnedForwardPass::~SkinnedForwardPass() = default;
bool SkinnedForwardPass::isReady() const { return impl_ != nullptr; }

bool SkinnedForwardPass::create() {
    if (impl_) return true;
    if (!fuhgl::gl::isInitialized() || !anim::GpuSkinner::supported()) return false;
    const char* vertexSource = shader::embeddedSource("forward/skinned.vert");
    const char* fragmentSource = shader::embeddedSource("forward/skinned.frag");
    
    auto next = std::make_unique<Impl>();
    fuhgl::Shader vertex(fuhgl::Shader::Type::Vertex), fragment(fuhgl::Shader::Type::Fragment);
    if (!vertex.compile(vertexSource) || !fragment.compile(fragmentSource) || !next->program.create()) {
        std::fprintf(stderr, "SkinnedForwardPass: %s%s\n", vertex.infoLog().c_str(), fragment.infoLog().c_str());
        return false;
    }
    next->program.attach(vertex);
    next->program.attach(fragment);
    if (!next->program.link()) {
        std::fprintf(stderr, "SkinnedForwardPass: %s\n", next->program.infoLog().c_str());
        return false;
    }
    next->program.bindUniformBlock("Palette", anim::kPaletteBinding);
    impl_ = std::move(next);
    return true;
}

std::size_t SkinnedForwardPass::draw(const fuhgl::Camera& camera, float aspect, const SkinnedLighting& lighting,
                                     const SkinnedFigure* figures, std::size_t count) {
    using namespace fuhgl;
    if (!impl_ || !figures || count == 0) return 0;
    gl::enable(gl::Cap::DepthTest);
    gl::depthFunc(gl::CompareFunc::Less);
    gl::depthMask(true);
    gl::enable(gl::Cap::CullFace);
    gl::cullFace(gl::Face::Back);
    gl::frontFace(true);
    const Program& p = impl_->program;
    p.use();
    p.setUniform("uViewProj", camera.viewProj(aspect));
    p.setUniform("uCamPos", camera.eye());
    p.setUniform("uToLight", math::normalize(lighting.toLight));
    p.setUniform("uLight", lighting.light);
    p.setUniform("uSky", lighting.sky);
    p.setUniform("uGround", lighting.ground);
    p.setUniform("uFogColor", lighting.fogColor);
    p.setUniform("uFogDensity", lighting.fogDensity);
    p.setUniform("uTexture", 0);
    const gl::GLint model = p.uniformLocation("uModel"), color = p.uniformLocation("uColor"), roughness = p.uniformLocation("uRoughness"),
                    softness = p.uniformLocation("uSoftness"), useTexture = p.uniformLocation("uUseTexture"),
                    cutoff = p.uniformLocation("uAlphaCutoff"), bump = p.uniformLocation("uBump");
    std::size_t triangles = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const SkinnedFigure& figure = figures[i];
        if (!figure.skinner || !figure.skinner->isReady() || !figure.parts) continue;
        figure.skinner->bindPalette();
        p.setUniform(model, figure.model);
        for (std::size_t k = 0; k < figure.partCount; ++k) {
            const SkinnedPart& part = figure.parts[k];
            p.setUniform(color, part.color);
            p.setUniform(roughness, part.roughness);
            p.setUniform(softness, part.softness);
            p.setUniform(useTexture, part.texture ? 1 : 0);
            p.setUniform(cutoff, part.texture ? part.alphaCutoff : 0.f);
            p.setUniform(bump, part.texture ? part.bump : 0.f);
            if (part.twoSided) gl::disable(gl::Cap::CullFace); else gl::enable(gl::Cap::CullFace);
            if (part.texture) part.texture->bind(gl::GL_TEXTURE0);
            figure.skinner->drawRange(part.first, part.count);
            triangles += static_cast<std::size_t>(part.count > 0 ? part.count : 0) / 3;
        }
    }
    gl::enable(gl::Cap::CullFace);
    VertexArray::unbind();
    return triangles;
}

} // namespace fuhglgraphics::render
