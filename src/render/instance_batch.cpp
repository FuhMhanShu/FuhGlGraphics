#include "fuhglgraphics/render/instance_batch.hpp"

#include <fuhgl/gl/buffer.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/gl/loader.hpp>
#include <fuhgl/gl/state.hpp>
#include <fuhgl/gl/vao.hpp>
#include <fuhgl/math/frustum.hpp>
#include <fuhgl/render/culling.hpp>
#include <fuhgl/render/mesh.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::render {

struct InstanceBatch::Impl {
    fuhgl::render::GpuCuller culler;             // GPU path
    fuhgl::VertexArray vao;                      // CPU path: mesh attribs 0..3 + instances 4..7
    fuhgl::Buffer instances{fuhgl::Buffer::Target::Array};
    std::vector<fuhgl::math::Mat4> world;        // all transforms (CPU culling)
    std::vector<fuhgl::math::Mat4> visible;      // compacted (CPU path)
    std::vector<int> visibleIdx;
};

InstanceBatch::InstanceBatch() : impl_(std::make_unique<Impl>()) {}
InstanceBatch::~InstanceBatch() = default;
InstanceBatch::InstanceBatch(InstanceBatch&&) noexcept = default;
InstanceBatch& InstanceBatch::operator=(InstanceBatch&&) noexcept = default;

bool InstanceBatch::create(fuhgl::render::Mesh& mesh, int maxInstances, bool allowGpu) {
    mesh_ = &mesh;
    max_ = std::max(maxInstances, 1);
    count_ = visible_ = 0;
    path_ = Path::None;
    const fuhgl::gl::Version v = fuhgl::gl::version();
    const bool compute = v.major > 4 || (v.major == 4 && v.minor >= 3);
    if (allowGpu && compute && impl_->culler.create(max_)) {
        impl_->culler.setMesh(mesh);
        path_ = Path::Gpu;
        return true;
    }
    // CPU path: own VAO over the mesh buffers (standard layout) + a divisor-1 mat4 buffer
    auto& vao = impl_->vao;
    if (!vao.create() || !impl_->instances.create(fuhgl::Buffer::Target::Array)) return false;
    vao.bind();
    mesh.vertexBuffer().bind();
    constexpr fuhgl::gl::GLsizei stride = fuhgl::render::MeshData::kVertexBytes;
    vao.setAttrib(0, 3, fuhgl::gl::GL_FLOAT, false, stride, 0);
    vao.setAttrib(1, 3, fuhgl::gl::GL_FLOAT, false, stride, 3 * sizeof(float));
    vao.setAttrib(2, 3, fuhgl::gl::GL_FLOAT, false, stride, 6 * sizeof(float));
    vao.setAttrib(3, 2, fuhgl::gl::GL_FLOAT, false, stride, 9 * sizeof(float));
    if (mesh.indexCount() > 0) vao.setElementBuffer(mesh.indexBuffer());
    impl_->instances.bind();
    impl_->instances.setData(static_cast<fuhgl::gl::GLsizeiptr>(sizeof(fuhgl::math::Mat4)) * max_, nullptr,
                             fuhgl::Buffer::Usage::StreamDraw);
    for (fuhgl::gl::GLuint i = 0; i < 4; ++i) {
        vao.setAttrib(4 + i, 4, fuhgl::gl::GL_FLOAT, false, sizeof(fuhgl::math::Mat4),
                      static_cast<fuhgl::gl::GLintptr>(i * 4 * sizeof(float)));
        vao.setDivisor(4 + i, 1);
    }
    fuhgl::VertexArray::unbind();
    path_ = Path::Cpu;
    return true;
}

void InstanceBatch::setTransforms(const fuhgl::math::Mat4* world, int count) {
    if (path_ == Path::None || !world) return;
    count_ = std::clamp(count, 0, max_);
    ++uploads_;
    impl_->world.assign(world, world + count_);
    if (path_ == Path::Gpu) impl_->culler.setInstances(world, count_);
    // shadows draw every instance through the mesh's own instance data
    if (count_ > 0) mesh_->setInstanceData(world, count_);
    else mesh_->clearInstanceData();
    // batch bounds: union of the instance spheres (centre = mean, radius = max distance)
    const fuhgl::math::Vec4 local = mesh_->boundingSphere();
    fuhgl::math::Vec3 c{0.f, 0.f, 0.f};
    std::vector<fuhgl::math::Vec4> spheres(static_cast<std::size_t>(count_));
    for (int i = 0; i < count_; ++i) {
        spheres[static_cast<std::size_t>(i)] = fuhgl::math::transformSphere(world[i], local);
        c = c + fuhgl::math::Vec3{spheres[static_cast<std::size_t>(i)].x, spheres[static_cast<std::size_t>(i)].y,
                                  spheres[static_cast<std::size_t>(i)].z};
    }
    if (count_ > 0) c = c * (1.f / static_cast<float>(count_));
    float r = 0.f;
    for (const auto& s : spheres)
        r = std::max(r, fuhgl::math::length(fuhgl::math::Vec3{s.x, s.y, s.z} - c) + s.w);
    bounds_ = {c.x, c.y, c.z, r};
}

void InstanceBatch::cullSpheres(const fuhgl::math::Mat4& viewProj, const fuhgl::math::Mat4* world, int count,
                                const fuhgl::math::Vec4& localSphere, std::vector<int>& visible) {
    visible.clear();
    const fuhgl::math::Frustum f = fuhgl::math::Frustum::fromViewProj(viewProj);
    for (int i = 0; i < count; ++i) {
        const fuhgl::math::Vec4 s = fuhgl::math::transformSphere(world[i], localSphere);
        if (f.containsSphere({s.x, s.y, s.z}, s.w)) visible.push_back(i);
    }
}

void InstanceBatch::cull(const fuhgl::math::Mat4& viewProj) {
    if (count_ <= 0) {
        visible_ = 0;
        return;
    }
    if (path_ == Path::Gpu) {
        impl_->culler.cull(viewProj);
        return;
    }
    if (path_ != Path::Cpu) return;
    cullSpheres(viewProj, impl_->world.data(), count_, mesh_->boundingSphere(), impl_->visibleIdx);
    impl_->visible.clear();
    for (int i : impl_->visibleIdx) impl_->visible.push_back(impl_->world[static_cast<std::size_t>(i)]);
    visible_ = static_cast<int>(impl_->visible.size());
    if (visible_ > 0) {
        impl_->instances.bind();
        impl_->instances.setSubData(0, static_cast<fuhgl::gl::GLsizeiptr>(sizeof(fuhgl::math::Mat4)) * visible_,
                                    impl_->visible.data());
    }
}

void InstanceBatch::draw() const {
    if (count_ <= 0) return;
    if (path_ == Path::Gpu) {
        impl_->culler.draw();
        return;
    }
    if (path_ != Path::Cpu || visible_ <= 0) return;
    impl_->vao.bind();
    if (mesh_->indexCount() > 0)
        fuhgl::gl::drawElementsInstanced(fuhgl::gl::Primitive::Triangles, mesh_->indexCount(), mesh_->indexType(),
                                         nullptr, visible_);
    else
        fuhgl::gl::drawArraysInstanced(fuhgl::gl::Primitive::Triangles, 0, mesh_->vertexCount(), visible_);
    fuhgl::VertexArray::unbind();
}

int InstanceBatch::visibleCount() {
    if (path_ == Path::Gpu) return impl_->culler.lastVisibleCount();
    return visible_;
}

} // namespace fuhglgraphics::render
