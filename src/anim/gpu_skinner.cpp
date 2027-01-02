#include "fuhglgraphics/anim/gpu_skinner.hpp"

#include <fuhgl/gl/info.hpp>
#include <fuhgl/gl/program.hpp>

#include <algorithm>
#include <cstdio>

namespace fuhglgraphics::anim {

struct GpuSkinner::Impl {};

GpuSkinner::GpuSkinner() : impl_(std::make_unique<Impl>()) {}
GpuSkinner::~GpuSkinner() = default;
GpuSkinner::GpuSkinner(GpuSkinner&&) noexcept = default;
GpuSkinner& GpuSkinner::operator=(GpuSkinner&&) noexcept = default;

bool GpuSkinner::supported() {
#if defined(FUHGL_GL_API_FAMILY_W2A)
    if (fuhgl::gl::api().es()) return fuhgl::gl::api().version.atLeast(3, 0);
#endif
    return fuhgl::gl::version().atLeast(3, 1);
}

bool GpuSkinner::create(const fuhgl::render::MeshData& base, const SkinWeights& skin) {
    if (!supported()) {
        std::fprintf(stderr, "fuhglgraphics::anim::GpuSkinner: needs GL >= 3.1 — CPU fallback\n");
        return false;
    }
    const std::size_t vcount = base.vertexCount();
    if (vcount == 0 || skin.joints.size() < vcount * 4 || skin.weights.size() < vcount * 4) {
        std::fprintf(stderr, "fuhglgraphics::anim::GpuSkinner: skin weights must have 4 joints + 4 "
                             "weights per vertex (%zu vertices)\n", vcount);
        return false;
    }
    if (!vao_.create()) return false;
    if (!vbo_.create(fuhgl::Buffer::Target::Array)) return false;
    vbo_.bind();
    vbo_.setData(static_cast<fuhgl::gl::GLsizeiptr>(base.vertices.size() * sizeof(float)),
                 base.vertices.data(), fuhgl::Buffer::Usage::StaticDraw);
    if (!joints_.create(fuhgl::Buffer::Target::Array)) return false;
    joints_.bind();
    joints_.setData(static_cast<fuhgl::gl::GLsizeiptr>(vcount * 4), skin.joints.data(),
                    fuhgl::Buffer::Usage::StaticDraw);
    if (!weights_.create(fuhgl::Buffer::Target::Array)) return false;
    weights_.bind();
    weights_.setData(static_cast<fuhgl::gl::GLsizeiptr>(skin.weights.size() * sizeof(float)),
                     skin.weights.data(), fuhgl::Buffer::Usage::StaticDraw);
    if (!base.indices.empty()) {
        if (!ibo_.create(fuhgl::Buffer::Target::ElementArray)) return false;
        ibo_.bind();
        ibo_.setData(static_cast<fuhgl::gl::GLsizeiptr>(base.indices.size() * sizeof(unsigned int)),
                     base.indices.data(), fuhgl::Buffer::Usage::StaticDraw);
    }
    // The block must be backed in full, also for fewer joints.
    const std::vector<fuhgl::math::Mat4> rest(kMaxPaletteJoints);
    if (!palette_.create(fuhgl::Buffer::Target::Uniform)) return false;
    palette_.bind();
    palette_.setData(static_cast<fuhgl::gl::GLsizeiptr>(rest.size() * sizeof(fuhgl::math::Mat4)), rest.data(),
                     fuhgl::Buffer::Usage::DynamicDraw);

    // VAO layout: standard 11-floats/vertex attribs 0..3 + joints(5) + weights(6)
    vao_.bind();
    vbo_.bind();
    constexpr fuhgl::gl::GLsizei kStride = fuhgl::render::MeshData::kVertexBytes;
    vao_.setAttrib(0, 3, fuhgl::gl::GL_FLOAT, false, kStride, 0);
    vao_.enableAttrib(0);
    vao_.setAttrib(1, 3, fuhgl::gl::GL_FLOAT, false, kStride, 3 * sizeof(float));
    vao_.enableAttrib(1);
    vao_.setAttrib(2, 3, fuhgl::gl::GL_FLOAT, false, kStride, 6 * sizeof(float));
    vao_.enableAttrib(2);
    vao_.setAttrib(3, 2, fuhgl::gl::GL_FLOAT, false, kStride, 9 * sizeof(float));
    vao_.enableAttrib(3);
    joints_.bind();
    vao_.setAttrib(5, 4, fuhgl::gl::GL_UNSIGNED_BYTE, false, 4, 0); // the shader reads them as vec4
    vao_.enableAttrib(5);
    weights_.bind();
    vao_.setAttrib(6, 4, fuhgl::gl::GL_FLOAT, false, 4 * sizeof(float), 0);
    vao_.enableAttrib(6);
    if (!base.indices.empty()) vao_.setElementBuffer(ibo_);
    fuhgl::VertexArray::unbind();

    vertexCount_ = static_cast<fuhgl::gl::GLsizei>(vcount);
    indexCount_ = static_cast<fuhgl::gl::GLsizei>(base.indices.size());
    jointCount_ = 0;
    for (std::size_t i = 0; i < vcount * 4; ++i)
        jointCount_ = std::max(jointCount_, static_cast<int>(skin.joints[i]) + 1);
    ready_ = true;
    return true;
}

void GpuSkinner::uploadPalette(const std::vector<fuhgl::math::Mat4>& palette) {
    if (!ready_ || palette.empty()) return;
    const std::size_t count = std::min<std::size_t>(palette.size(), kMaxPaletteJoints);
    palette_.bind();
    palette_.setSubData(0, static_cast<fuhgl::gl::GLsizeiptr>(count * sizeof(fuhgl::math::Mat4)), palette.data());
    palette_.bindBase(kPaletteBinding);
}

void GpuSkinner::bindPalette() const {
    if (ready_) palette_.bindBase(kPaletteBinding);
}

void GpuSkinner::draw() const {
    if (!ready_) return;
    vao_.bind();
    auto& f = fuhgl::gl::functions();
    if (indexCount_ > 0)
        f.glDrawElements(fuhgl::gl::GL_TRIANGLES, indexCount_, fuhgl::gl::GL_UNSIGNED_INT, nullptr);
    else
        f.glDrawArrays(fuhgl::gl::GL_TRIANGLES, 0, vertexCount_);
}

void GpuSkinner::drawRange(fuhgl::gl::GLsizei first, fuhgl::gl::GLsizei count) const {
    if (!ready_ || first < 0 || count <= 0 || first > indexCount_ || count > indexCount_ - first) return;
    vao_.bind();
    fuhgl::gl::functions().glDrawElements(fuhgl::gl::GL_TRIANGLES, count, fuhgl::gl::GL_UNSIGNED_INT,
                                          reinterpret_cast<const void*>(static_cast<std::size_t>(first) * sizeof(unsigned int)));
}

bool GpuSkinner::updateVertices(const fuhgl::render::MeshData& base) {
    if (!ready_ || base.vertexCount() != static_cast<std::size_t>(vertexCount_)) return false;
    vbo_.bind();
    vbo_.setSubData(0, static_cast<fuhgl::gl::GLsizeiptr>(base.vertices.size() * sizeof(float)), base.vertices.data());
    return true;
}

} // namespace fuhglgraphics::anim
