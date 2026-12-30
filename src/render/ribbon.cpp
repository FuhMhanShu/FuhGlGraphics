#include "fuhglgraphics/render/ribbon.hpp"
#include "fuhglgraphics/shader/embedded_shaders.hpp"
#include "transparent_pass_state.hpp"

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/state.hpp>
#include <fuhgl/gl/glsl_variants.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <new>
#include <string>
#include <type_traits>
#include <utility>

namespace fuhglgraphics::render {
namespace {
using namespace fuhgl::math;
constexpr float minDistance = 1e-5f;

bool bounded(float value, float minimum, float maximum) {
    return std::isfinite(value) && value >= minimum && value <= maximum;
}

bool validPoint(const RibbonPoint& p) {
    return bounded(p.position.x, -1e6f, 1e6f) &&
           bounded(p.position.y, -1e6f, 1e6f) &&
           bounded(p.position.z, -1e6f, 1e6f) &&
           bounded(p.width, 0.f, 1e4f) &&
           bounded(p.color.x, 0.f, 1.f) && bounded(p.color.y, 0.f, 1.f) &&
           bounded(p.color.z, 0.f, 1.f) && bounded(p.color.w, 0.f, 1.f);
}

// Scale first to avoid overflow/underflow for arbitrary finite directions.
Vec3 unitDirection(const Vec3& direction) {
    if (!std::isfinite(direction.x) || !std::isfinite(direction.y) ||
        !std::isfinite(direction.z)) return {};
    const float magnitude = std::max({std::abs(direction.x), std::abs(direction.y),
                                      std::abs(direction.z)});
    return magnitude > 0.f ? normalize(direction / magnitude) : Vec3{};
}

Vec3 ribbonSide(const Vec3& tangent, const Vec3& backward, const Vec3& previous) {
    Vec3 side = cross(backward, tangent);
    // Edge-on segments have no unique projected side. Project the previous
    // side into the new tangent plane, preserving continuity if possible.
    if (lengthSq(side) < minDistance * minDistance)
        side = previous - tangent * dot(previous, tangent);
    if (lengthSq(side) < minDistance * minDistance) {
        const Vec3 axis = std::abs(tangent.x) < 0.8f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
        side = cross(axis, tangent);
    }
    side = normalize(side);
    return dot(side, previous) < 0.f ? -side : side;
}
} // namespace

bool RibbonGeometry::build(const RibbonPoint* points, std::size_t count, const Vec3& viewDirection) {
    vertexCount = 0;
    const Vec3 backward = unitDirection(viewDirection);
    if (backward == Vec3{} || count > maxRibbonPoints || (count && !points)) return false;
    std::array<std::size_t, maxRibbonPoints> distinct{};
    std::array<float, maxRibbonPoints> distance{};
    std::size_t used = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (!validPoint(points[i])) return false;
        if (used) {
            const float lengthToLast = length(points[i].position - points[distinct[used - 1]].position);
            if (lengthToLast < minDistance) continue;
            distance[used] = distance[used - 1] + lengthToLast;
        }
        distinct[used++] = i;
    }
    if (used < 2) return true;

    Vec3 previousSide{};
    for (std::size_t i = 0; i < used; ++i) {
        const RibbonPoint& point = points[distinct[i]];
        const Vec3 incoming = i ? normalize(point.position - points[distinct[i - 1]].position) : Vec3{};
        const Vec3 outgoing = i + 1 < used ? normalize(points[distinct[i + 1]].position - point.position) : Vec3{};
        Vec3 tangent = incoming + outgoing;
        // Exact/near reversal: choose the outgoing direction, not a tiny
        // unstable average. The final point has only its incoming tangent.
        tangent = lengthSq(tangent) < minDistance * minDistance ? outgoing : normalize(tangent);
        const Vec3 side = ribbonSide(tangent, backward, previousSide);
        previousSide = side;
        const Vec3 offset = side * (0.5f * point.width);
        const float u = distance[i] / distance[used - 1];
        vertices[2 * i]     = {point.position - offset, point.color, {u, 0.f}};
        vertices[2 * i + 1] = {point.position + offset, point.color, {u, 1.f}};
    }
    vertexCount = 2 * used;
    return true;
}

struct RibbonRenderer::Impl {
    fuhgl::Program program;
    fuhgl::Program depthProgram;
    bool depthProgramAttempted = false;
    fuhgl::Program texturedProgram, texturedDepthProgram;
    bool texturedAttempted = false, texturedDepthAttempted = false;
    fuhgl::VertexArray vao;
    fuhgl::Buffer buffer;
    RibbonGeometry geometry;
};

RibbonRenderer::RibbonRenderer() = default;
RibbonRenderer::~RibbonRenderer() = default;
RibbonRenderer::RibbonRenderer(RibbonRenderer&&) noexcept = default;
RibbonRenderer& RibbonRenderer::operator=(RibbonRenderer&&) noexcept = default;

namespace {
bool buildRibbonProgram(fuhgl::Program& program, bool sampledDepth, bool textured = false) {
    using namespace fuhgl;
    const char* vertexSource = shader::embeddedSource("effects/ribbon.vert");
    const char* fragmentSource = shader::embeddedSource("effects/ribbon.frag");
    if (!vertexSource || !fragmentSource) return false;
    // Keep the forward program sampler-free (including WebGL feedback-loop
    // validation); both variants use the exact same edge/blend shader source.
    std::string depthSource;
    if (sampledDepth || textured) {
        depthSource = fragmentSource;
        const auto versionEnd = depthSource.find('\n');
        if (versionEnd == std::string::npos) return false;
        if (sampledDepth) depthSource.insert(versionEnd + 1, "#define RIBBON_SCENE_DEPTH 1\n");
        if (textured) depthSource.insert(versionEnd + 1, "#define RIBBON_TEXTURE 1\n");
        fragmentSource = depthSource.c_str();
    }
    // Core's ES converter inserts default precision declarations directly
    // after #version. Optional extension directives must precede those
    // declarations. Use its existing conversion, then insert the guarded
    // preamble at that location; WebGL/ESSL 300 remains unchanged.
    std::string esFragmentSource;
    if (gl::activeGlslTarget() == gl::GlslTarget::Glsl310Es) {
        esFragmentSource = gl::makeGlslVariant(fragmentSource, gl::GlslTarget::Glsl310Es).source;
        const auto versionEnd = esFragmentSource.find('\n');
        if (versionEnd == std::string::npos) return false;
        esFragmentSource.insert(versionEnd + 1,
            "#if defined(GL_EXT_gpu_shader5)\n"
            "#extension GL_EXT_gpu_shader5 : enable\n"
            "#define RIBBON_PRECISE precise\n"
            "#elif defined(GL_OES_gpu_shader5)\n"
            "#extension GL_OES_gpu_shader5 : enable\n"
            "#define RIBBON_PRECISE precise\n"
            "#endif\n");
        fragmentSource = esFragmentSource.c_str();
    }
    Shader vertex(Shader::Type::Vertex), fragment(Shader::Type::Fragment);
    if (!vertex.compile(vertexSource) || !fragment.compile(fragmentSource)) {
        std::fprintf(stderr, "RibbonRenderer: shader: %s%s\n",
                     vertex.infoLog().c_str(), fragment.infoLog().c_str());
        return false;
    }
    if (!program.create()) return false;
    program.attach(vertex);
    program.attach(fragment);
    if (!program.link()) {
        std::fprintf(stderr, "RibbonRenderer: %s\n", program.infoLog().c_str());
        return false;
    }
    return true;
}

// Unit zero is private to the color sample during this draw; the deferred
// scene depth remains on unit one. Preserve even a caller-bound sampler.
class ScopedRibbonTexture {
public:
    explicit ScopedRibbonTexture(const fuhgl::Texture* texture) : bound_(texture != nullptr) {
        using namespace fuhgl::gl;
        if (!bound_) return;
        const auto& gl = functions();
        gl.glGetIntegerv(0x84E0, &active_); // GL_ACTIVE_TEXTURE
        gl.glActiveTexture(GL_TEXTURE0);
        gl.glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture_);
        samplerObjects_ = gl.glBindSampler && (version().atLeast(3, 3) || api().es());
        if (samplerObjects_) {
            gl.glGetIntegerv(GL_SAMPLER_BINDING, &sampler_);
            gl.glBindSampler(0, 0);
        }
        texture->bind(GL_TEXTURE0);
    }
    ~ScopedRibbonTexture() {
        using namespace fuhgl::gl;
        if (!bound_) return;
        const auto& gl = functions();
        gl.glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture_));
        if (samplerObjects_) gl.glBindSampler(0, static_cast<GLuint>(sampler_));
        gl.glActiveTexture(static_cast<GLenum>(active_));
    }
    ScopedRibbonTexture(const ScopedRibbonTexture&) = delete;
    ScopedRibbonTexture& operator=(const ScopedRibbonTexture&) = delete;
private:
    bool bound_, samplerObjects_ = false;
    fuhgl::gl::GLint active_ = 0, texture_ = 0, sampler_ = 0;
};
} // namespace

bool RibbonRenderer::create() try {
    using namespace fuhgl;
    using namespace fuhgl::gl;
    if (isReady()) return true;
    if (!isInitialized()) return false;
    auto candidate = std::make_unique<Impl>();
    if (!buildRibbonProgram(candidate->program, false)) return false;
    // The existing transparent-pass guard also restores the caller's VAO
    // and generic array-buffer binding when configuring our private layout.
    const detail::ScopedTransparentPass restoreState;
    if (!candidate->vao.create() || !candidate->buffer.create(Buffer::Target::Array)) return false;
    candidate->vao.bind();
    candidate->buffer.bind();
    candidate->buffer.setData(sizeof(candidate->geometry.vertices), nullptr, Buffer::Usage::DynamicDraw);
    static_assert(std::is_standard_layout<RibbonVertex>::value, "vertex layout must be standard");
    candidate->vao.setAttrib(0, 3, GL_FLOAT, false, sizeof(RibbonVertex), offsetof(RibbonVertex, position));
    candidate->vao.setAttrib(1, 4, GL_FLOAT, false, sizeof(RibbonVertex), offsetof(RibbonVertex, color));
    candidate->vao.setAttrib(2, 2, GL_FLOAT, false, sizeof(RibbonVertex), offsetof(RibbonVertex, uv));
    if (lastError() != Error::NoError) return false;
    impl_ = std::move(candidate);
    return true;
} catch (const std::bad_alloc&) {
    return false;
}

bool RibbonRenderer::draw(const fuhgl::Camera& camera, float aspect,
                          const RibbonPoint* points, std::size_t count, RibbonBlend blend,
                          const fuhgl::Texture* texture) {
    return drawInternal(camera, aspect, {}, points, count, blend, false, texture);
}

bool RibbonRenderer::drawDepthSampled(const fuhgl::Camera& camera, float aspect,
                                     const Vec2& jitterNdc, const RibbonPoint* points,
                                     std::size_t count, RibbonBlend blend, const fuhgl::Texture* texture) {
    return drawInternal(camera, aspect, jitterNdc, points, count, blend, true, texture);
}

bool RibbonRenderer::drawInternal(const fuhgl::Camera& camera, float aspect,
                                  const Vec2& jitterNdc, const RibbonPoint* points,
                                  std::size_t count, RibbonBlend blend, bool sampledDepth,
                                  const fuhgl::Texture* texture) try {
    using namespace fuhgl::gl;
    if (!isReady() || !std::isfinite(aspect) || aspect <= 0.f ||
        (blend != RibbonBlend::Alpha && blend != RibbonBlend::Additive)) return false;
    if (texture && (!*texture || texture->target() != fuhgl::Texture::Target::Tex2D ||
                    texture->width() <= 0 || texture->height() <= 0 ||
                    texture->internalFormat() != GL_RGBA8)) return false;
    const auto view = camera.view();
    const auto projection = camera.projection(aspect) * view;
    const auto viewProjection = sampledDepth ? jitterViewProj(projection, jitterNdc) : projection;
    for (float value : viewProjection.m) if (!std::isfinite(value)) return false;
    const Vec3 backward{view(0, 2), view(1, 2), view(2, 2)};
    auto& geometry = impl_->geometry;
    if (!geometry.build(points, count, backward) || !geometry.vertexCount) return false;
    const detail::ScopedTransparentPass restoreState;
    if (sampledDepth) {
        // The HDR target has no depth attachment. Compare with the G-buffer
        // in the fragment shader instead, leaving the physical depth untouched.
        disable(Cap::DepthTest);
        if (!texture && !impl_->depthProgramAttempted) {
            impl_->depthProgramAttempted = true;
            fuhgl::Program candidate;
            if (buildRibbonProgram(candidate, true))
                impl_->depthProgram = std::move(candidate);
        }
        if (!texture && !impl_->depthProgram.id()) return false;
    }
    auto& program = texture
        ? (sampledDepth ? impl_->texturedDepthProgram : impl_->texturedProgram)
        : (sampledDepth ? impl_->depthProgram : impl_->program);
    if (texture) {
        auto& attempted = sampledDepth ? impl_->texturedDepthAttempted : impl_->texturedAttempted;
        if (!attempted) {
            attempted = true;
            fuhgl::Program candidate;
            if (buildRibbonProgram(candidate, sampledDepth, true)) program = std::move(candidate);
        }
        if (!program.id()) return false;
    }
    const ScopedRibbonTexture restoreTexture(texture);
    blendFuncSeparate(BlendFactor::SrcAlpha,
                      blend == RibbonBlend::Additive ? BlendFactor::One : BlendFactor::OneMinusSrcAlpha,
                      BlendFactor::One, BlendFactor::OneMinusSrcAlpha);
    program.use();
    program.setUniform("uViewProj", viewProjection);
    if (sampledDepth) program.setUniform("uSceneDepth", 1);
    if (texture) program.setUniform("uRibbonTexture", 0);
    impl_->vao.bind();
    impl_->buffer.bind();
    impl_->buffer.setSubData(0, geometry.vertexCount * sizeof(RibbonVertex), geometry.vertices.data());
    drawArrays(Primitive::TriangleStrip, 0, static_cast<GLsizei>(geometry.vertexCount));
    return true;
} catch (const std::bad_alloc&) {
    return false;
}

} // namespace fuhglgraphics::render
