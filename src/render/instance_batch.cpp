#include "fuhglgraphics/render/instance_batch.hpp"

#include <fuhgl/gl/buffer.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/gl/loader.hpp>
#include <fuhgl/gl/state.hpp>
#include <fuhgl/gl/vao.hpp>
#include <fuhgl/math/frustum.hpp>
#include <fuhgl/render/culling.hpp>
#include <fuhgl/render/lod.hpp>
#include <fuhgl/render/mesh.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::render {

namespace {
constexpr float kInf = 3.0e38f;
} // namespace

struct InstanceBatch::Impl {
    struct Level {
        fuhgl::render::Mesh* mesh = nullptr;
        float minDist = 0.f, maxDist = kInf;
        fuhgl::render::GpuCuller culler;             // GPU path
        fuhgl::VertexArray vao;                      // CPU path: mesh attribs 0..3 + instances 4..7
        fuhgl::Buffer instances{fuhgl::Buffer::Target::Array};
        std::vector<fuhgl::math::Mat4> visible;      // CPU path, compacted
    };
    std::vector<Level> levels;
    std::vector<float> distances;                    // LOD switch distances (levels-1)
    fuhgl::math::Vec4 sphere{0.f, 0.f, 0.f, 1.f};    // object-space sphere shared by all levels
    std::vector<fuhgl::math::Mat4> world;            // all transforms
    std::vector<int> visibleIdx;
};

InstanceBatch::InstanceBatch() : impl_(std::make_unique<Impl>()) {}
InstanceBatch::~InstanceBatch() = default;
InstanceBatch::InstanceBatch(InstanceBatch&&) noexcept = default;
InstanceBatch& InstanceBatch::operator=(InstanceBatch&&) noexcept = default;

int InstanceBatch::levelCount() const { return static_cast<int>(impl_->levels.size()); }

bool InstanceBatch::setupLevels(int maxInstances, bool allowGpu) {
    max_ = std::max(maxInstances, 1);
    count_ = visible_ = 0;
    path_ = Path::None;
    const fuhgl::gl::Version v = fuhgl::gl::version();
    bool gpu = allowGpu && (v.major > 4 || (v.major == 4 && v.minor >= 3));
#ifndef FUHGL_GPU_CULLER_F49
    if (impl_->levels.size() > 1) gpu = false; // distance bands need FuhGLCore F49
#endif
    if (gpu) {
        for (Impl::Level& l : impl_->levels) {
            if (!l.culler.create(max_)) {
                gpu = false;
                break;
            }
            l.culler.setMesh(*l.mesh);
#ifdef FUHGL_GPU_CULLER_F49
            l.culler.setBoundingSphere(impl_->sphere);
            l.culler.setDistanceRange(l.minDist, l.maxDist);
#endif
        }
        if (gpu) {
            path_ = Path::Gpu;
            return true;
        }
    }
    // CPU path: per level an own VAO over the level mesh buffers + a divisor-1 mat4 buffer
    constexpr fuhgl::gl::GLsizei stride = fuhgl::render::MeshData::kVertexBytes;
    for (Impl::Level& l : impl_->levels) {
        if (!l.vao.create() || !l.instances.create(fuhgl::Buffer::Target::Array)) return false;
        l.vao.bind();
        l.mesh->vertexBuffer().bind();
        l.vao.setAttrib(0, 3, fuhgl::gl::GL_FLOAT, false, stride, 0);
        l.vao.setAttrib(1, 3, fuhgl::gl::GL_FLOAT, false, stride, 3 * sizeof(float));
        l.vao.setAttrib(2, 3, fuhgl::gl::GL_FLOAT, false, stride, 6 * sizeof(float));
        l.vao.setAttrib(3, 2, fuhgl::gl::GL_FLOAT, false, stride, 9 * sizeof(float));
        if (l.mesh->indexCount() > 0) l.vao.setElementBuffer(l.mesh->indexBuffer());
        l.instances.bind();
        l.instances.setData(static_cast<fuhgl::gl::GLsizeiptr>(sizeof(fuhgl::math::Mat4)) * max_, nullptr,
                            fuhgl::Buffer::Usage::StreamDraw);
        for (fuhgl::gl::GLuint i = 0; i < 4; ++i) {
            l.vao.setAttrib(4 + i, 4, fuhgl::gl::GL_FLOAT, false, sizeof(fuhgl::math::Mat4),
                            static_cast<fuhgl::gl::GLintptr>(i * 4 * sizeof(float)));
            l.vao.setDivisor(4 + i, 1);
        }
        fuhgl::VertexArray::unbind();
    }
    path_ = Path::Cpu;
    return true;
}

bool InstanceBatch::create(fuhgl::render::Mesh& mesh, int maxInstances, bool allowGpu) {
    impl_->levels.clear();
    impl_->levels.emplace_back();
    impl_->levels.back().mesh = &mesh;
    impl_->distances.clear();
    impl_->sphere = mesh.boundingSphere();
    mesh_ = &mesh;
    return setupLevels(maxInstances, allowGpu);
}

bool InstanceBatch::create(fuhgl::render::LodMesh& lod, int maxInstances, bool allowGpu) {
    if (lod.levelCount() <= 0) return false;
    impl_->levels.clear();
    impl_->distances = lod.distances();
    impl_->sphere = lod.boundingSphere();
    for (int i = 0; i < lod.levelCount(); ++i) {
        impl_->levels.emplace_back();
        Impl::Level& l = impl_->levels.back();
        // LodMesh hands out const levels; the batch owns their instance data (like addLodMesh)
        l.mesh = const_cast<fuhgl::render::Mesh*>(&lod.level(i));
        l.minDist = i == 0 ? 0.f : impl_->distances[static_cast<std::size_t>(i - 1)];
        l.maxDist = i + 1 < lod.levelCount() ? impl_->distances[static_cast<std::size_t>(i)] : kInf;
    }
    mesh_ = impl_->levels.front().mesh;
    return setupLevels(maxInstances, allowGpu);
}

void InstanceBatch::setTransforms(const fuhgl::math::Mat4* world, int count) {
    if (path_ == Path::None || (!world && count > 0)) return; // (nullptr, 0) empties the batch
    count_ = std::clamp(count, 0, max_);
    ++uploads_;
    impl_->world.assign(world, world + count_);
    if (path_ == Path::Gpu)
        for (Impl::Level& l : impl_->levels) l.culler.setInstances(world, count_);
    // shadows draw every instance through level 0's own instance data
    if (count_ > 0) mesh_->setInstanceData(world, count_);
    else mesh_->clearInstanceData();
    // batch bounds: union of the instance spheres (centre = mean, radius = max distance)
    fuhgl::math::Vec3 c{0.f, 0.f, 0.f};
    std::vector<fuhgl::math::Vec4> spheres(static_cast<std::size_t>(count_));
    for (int i = 0; i < count_; ++i) {
        const fuhgl::math::Vec4 s = fuhgl::math::transformSphere(world[i], impl_->sphere);
        spheres[static_cast<std::size_t>(i)] = s;
        c = c + fuhgl::math::Vec3{s.x, s.y, s.z};
    }
    if (count_ > 0) c = c * (1.f / static_cast<float>(count_));
    float r = 0.f;
    for (const auto& s : spheres) r = std::max(r, fuhgl::math::length(fuhgl::math::Vec3{s.x, s.y, s.z} - c) + s.w);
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

int InstanceBatch::lodLevel(const fuhgl::math::Mat4& world, const fuhgl::math::Vec4& localSphere,
                            const fuhgl::math::Vec3& cameraPos, const std::vector<float>& distances) {
    const fuhgl::math::Vec4 s = fuhgl::math::transformSphere(world, localSphere);
    const float d = fuhgl::math::length(fuhgl::math::Vec3{s.x, s.y, s.z} - cameraPos);
    int level = 0;
    for (std::size_t i = 0; i < distances.size(); ++i)
        if (d >= distances[i]) level = static_cast<int>(i) + 1;
    return level;
}

void InstanceBatch::cull(const fuhgl::math::Mat4& viewProj, const fuhgl::math::Vec3& cameraPos) {
    visible_ = 0;
    if (count_ <= 0) return;
    if (path_ == Path::Gpu) {
        for (Impl::Level& l : impl_->levels) {
#ifdef FUHGL_GPU_CULLER_F49
            l.culler.cull(viewProj, cameraPos);
#else
            l.culler.cull(viewProj); // single level only (LOD batches use the CPU path)
#endif
        }
        return;
    }
    if (path_ != Path::Cpu) return;
    cullSpheres(viewProj, impl_->world.data(), count_, impl_->sphere, impl_->visibleIdx);
    for (Impl::Level& l : impl_->levels) l.visible.clear();
    const bool lod = impl_->levels.size() > 1;
    for (int i : impl_->visibleIdx) {
        const fuhgl::math::Mat4& m = impl_->world[static_cast<std::size_t>(i)];
        const int level = lod ? std::min(lodLevel(m, impl_->sphere, cameraPos, impl_->distances),
                                         static_cast<int>(impl_->levels.size()) - 1)
                              : 0;
        impl_->levels[static_cast<std::size_t>(level)].visible.push_back(m);
    }
    for (Impl::Level& l : impl_->levels) {
        const int n = static_cast<int>(l.visible.size());
        visible_ += n;
        if (n > 0) {
            l.instances.bind();
            l.instances.setSubData(0, static_cast<fuhgl::gl::GLsizeiptr>(sizeof(fuhgl::math::Mat4)) * n,
                                   l.visible.data());
        }
    }
}

void InstanceBatch::draw() const {
    if (count_ <= 0) return;
    for (const Impl::Level& l : impl_->levels) {
        if (path_ == Path::Gpu) {
            l.culler.draw();
            continue;
        }
        const int n = static_cast<int>(l.visible.size());
        if (path_ != Path::Cpu || n <= 0) continue;
        l.vao.bind();
        if (l.mesh->indexCount() > 0)
            fuhgl::gl::drawElementsInstanced(fuhgl::gl::Primitive::Triangles, l.mesh->indexCount(), l.mesh->indexType(),
                                             nullptr, n);
        else
            fuhgl::gl::drawArraysInstanced(fuhgl::gl::Primitive::Triangles, 0, l.mesh->vertexCount(), n);
        fuhgl::VertexArray::unbind();
    }
}

int InstanceBatch::visibleCount(int level) {
    if (level < 0 || level >= levelCount()) return 0;
    Impl::Level& l = impl_->levels[static_cast<std::size_t>(level)];
    if (path_ == Path::Gpu) return l.culler.lastVisibleCount();
    return static_cast<int>(l.visible.size());
}

int InstanceBatch::visibleCount() {
    if (path_ != Path::Gpu) return visible_;
    int n = 0;
    for (int i = 0; i < levelCount(); ++i) n += visibleCount(i);
    return n;
}

} // namespace fuhglgraphics::render
