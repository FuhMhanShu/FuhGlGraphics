#include "fuhglgraphics/render/instance_batch.hpp"
#include "fuhglgraphics/render/gpu_culling.hpp"
#include "fuhglgraphics/render/impostor.hpp"

#include <fuhgl/gl/buffer.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/gl/loader.hpp>
#include <fuhgl/gl/state.hpp>
#include <fuhgl/gl/vao.hpp>
#include <fuhgl/math/frustum.hpp>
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
        float baseMin = 0.f, baseMax = kInf;         // band without impostors
        GpuInstanceCuller culler;                   // GPU path (P5: own culler, Hi-Z)
        fuhgl::VertexArray vao;                      // CPU path: mesh attribs 0..3 + instances 4..7
        fuhgl::Buffer instances{fuhgl::Buffer::Target::Array};
        std::vector<fuhgl::math::Mat4> visible;      // CPU path, compacted
        std::vector<int> casters;                    // instances in the mesh's instance data (levels > 0)
    };
    std::vector<Level> levels;
    std::vector<float> distances;                    // LOD switch distances (levels-1)
    fuhgl::math::Vec4 sphere{0.f, 0.f, 0.f, 1.f};    // object-space sphere shared by all levels
    std::vector<fuhgl::math::Mat4> world;            // all transforms
    std::vector<int> visibleIdx;
    // P4 impostor band
    std::unique_ptr<Level> imp;
    const Impostor* impostor = nullptr;
    float impDist = 0.f, impScale = 1.f;
    bool impActive = false;
    // P5 shadow caster culling: instances currently in the mesh's instance data
    std::vector<int> shadowIdx, shadowTmp;
    std::vector<fuhgl::math::Mat4> shadowMats;
    bool shadowAll = true;
    std::vector<int> prepared;                       // casters that can reach the view
};

namespace {
// CPU path: a VAO over the level mesh buffers + a divisor-1 mat4 buffer
bool setupCpuLevel(fuhgl::render::Mesh& mesh, fuhgl::VertexArray& vao, fuhgl::Buffer& instances, int maxInstances) {
    constexpr fuhgl::gl::GLsizei stride = fuhgl::render::MeshData::kVertexBytes;
    if (!vao.create() || !instances.create(fuhgl::Buffer::Target::Array)) return false;
    vao.bind();
    mesh.vertexBuffer().bind();
    vao.setAttrib(0, 3, fuhgl::gl::GL_FLOAT, false, stride, 0);
    vao.setAttrib(1, 3, fuhgl::gl::GL_FLOAT, false, stride, 3 * sizeof(float));
    vao.setAttrib(2, 3, fuhgl::gl::GL_FLOAT, false, stride, 6 * sizeof(float));
    vao.setAttrib(3, 2, fuhgl::gl::GL_FLOAT, false, stride, 9 * sizeof(float));
    if (mesh.indexCount() > 0) vao.setElementBuffer(mesh.indexBuffer());
    instances.bind();
    instances.setData(static_cast<fuhgl::gl::GLsizeiptr>(sizeof(fuhgl::math::Mat4)) * maxInstances, nullptr,
                      fuhgl::Buffer::Usage::StreamDraw);
    for (fuhgl::gl::GLuint i = 0; i < 4; ++i) {
        vao.setAttrib(4 + i, 4, fuhgl::gl::GL_FLOAT, false, sizeof(fuhgl::math::Mat4),
                      static_cast<fuhgl::gl::GLintptr>(i * 4 * sizeof(float)));
        vao.setDivisor(4 + i, 1);
    }
    fuhgl::VertexArray::unbind();
    return true;
}

void drawCpuLevel(const fuhgl::render::Mesh& mesh, const fuhgl::VertexArray& vao, int n) {
    if (n <= 0) return;
    vao.bind();
    if (mesh.indexCount() > 0)
        fuhgl::gl::drawElementsInstanced(fuhgl::gl::Primitive::Triangles, mesh.indexCount(), mesh.indexType(), nullptr, n);
    else
        fuhgl::gl::drawArraysInstanced(fuhgl::gl::Primitive::Triangles, 0, mesh.vertexCount(), n);
    fuhgl::VertexArray::unbind();
}
} // namespace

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
    if (gpu) {
        for (Impl::Level& l : impl_->levels) {
            if (!l.culler.create(max_)) {
                gpu = false;
                break;
            }
            l.culler.setMesh(*l.mesh);
            l.culler.setBoundingSphere(impl_->sphere);
            l.culler.setDistanceRange(l.minDist, l.maxDist);
        }
        if (gpu) {
            path_ = Path::Gpu;
            return true;
        }
    }
    // CPU path: per level an own VAO over the level mesh buffers + a divisor-1 mat4 buffer
    for (Impl::Level& l : impl_->levels)
        if (!setupCpuLevel(*l.mesh, l.vao, l.instances, max_)) return false;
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
    impl_->imp.reset();
    impl_->impostor = nullptr;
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
        l.baseMin = l.minDist;
        l.baseMax = l.maxDist;
    }
    mesh_ = impl_->levels.front().mesh;
    impl_->imp.reset();
    impl_->impostor = nullptr;
    return setupLevels(maxInstances, allowGpu);
}

void InstanceBatch::setTransforms(const fuhgl::math::Mat4* world, int count) {
    if (path_ == Path::None || (!world && count > 0)) return; // (nullptr, 0) empties the batch
    count_ = std::clamp(count, 0, max_);
    ++uploads_;
    impl_->world.assign(world, world + count_);
    if (path_ == Path::Gpu)
        for (Impl::Level& l : impl_->levels) l.culler.setInstances(world, count_);
    if (path_ == Path::Gpu && impl_->imp) impl_->imp->culler.setInstances(world, count_);
    // shadows draw every instance through level 0's own instance data
    if (count_ > 0) mesh_->setInstanceData(world, count_);
    else mesh_->clearInstanceData();
    impl_->shadowAll = true;
    impl_->shadowIdx.clear();
    impl_->prepared.clear();
    for (Impl::Level& l : impl_->levels) l.casters.clear();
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

void InstanceBatch::cull(const fuhgl::math::Mat4& viewProj, const fuhgl::math::Vec3& cameraPos,
                         const HiZPyramid* occlusion) {
    visible_ = 0;
    if (count_ <= 0) return;
    if (path_ == Path::Gpu) {
        if (impl_->imp && impl_->impActive) impl_->imp->culler.cull(viewProj, cameraPos, occlusion);
        for (Impl::Level& l : impl_->levels) l.culler.cull(viewProj, cameraPos, occlusion);
        return;
    }
    if (path_ != Path::Cpu) return;
    cullSpheres(viewProj, impl_->world.data(), count_, impl_->sphere, impl_->visibleIdx);
    for (Impl::Level& l : impl_->levels) l.visible.clear();
    Impl::Level* imp = impl_->imp && impl_->impActive ? impl_->imp.get() : nullptr;
    if (impl_->imp) impl_->imp->visible.clear();
    const float impDist = impl_->impDist * impl_->impScale;
    const bool lod = impl_->levels.size() > 1;
    for (int i : impl_->visibleIdx) {
        const fuhgl::math::Mat4& m = impl_->world[static_cast<std::size_t>(i)];
        if (imp) {
            const fuhgl::math::Vec4 ws = fuhgl::math::transformSphere(m, impl_->sphere);
            if (fuhgl::math::length(fuhgl::math::Vec3{ws.x, ws.y, ws.z} - cameraPos) >= impDist) {
                imp->visible.push_back(m);
                continue;
            }
        }
        const int level = lod ? std::min(lodLevel(m, impl_->sphere, cameraPos, impl_->distances),
                                         static_cast<int>(impl_->levels.size()) - 1)
                              : 0;
        impl_->levels[static_cast<std::size_t>(level)].visible.push_back(m);
    }
    auto upload = [&](Impl::Level& l) {
        const int n = static_cast<int>(l.visible.size());
        visible_ += n;
        if (n > 0) {
            l.instances.bind();
            l.instances.setSubData(0, static_cast<fuhgl::gl::GLsizeiptr>(sizeof(fuhgl::math::Mat4)) * n,
                                   l.visible.data());
        }
    };
    for (Impl::Level& l : impl_->levels) upload(l);
    if (imp) upload(*imp);
}

void InstanceBatch::draw() const {
    if (count_ <= 0) return;
    for (const Impl::Level& l : impl_->levels) {
        if (path_ == Path::Gpu) {
            l.culler.draw();
            continue;
        }
        if (path_ == Path::Cpu) drawCpuLevel(*l.mesh, l.vao, static_cast<int>(l.visible.size()));
    }
}

// --- P4 impostors -------------------------------------------------------------------------------

void InstanceBatch::setImpostor(const Impostor* impostor, float distance) {
    if (impostor && !impostor->ready()) impostor = nullptr;
    impl_->impDist = std::max(distance, 0.f);
    if (impostor == impl_->impostor) {
        applyBands();
        return;
    }
    impl_->impostor = impostor;
    impl_->imp.reset();
    if (impostor && path_ != Path::None) {
        auto l = std::make_unique<Impl::Level>();
        l->mesh = &impostor->quad();
        bool ok = true;
        if (path_ == Path::Gpu) {
            ok = l->culler.create(max_);
            if (ok) {
                l->culler.setMesh(*l->mesh);
                l->culler.setBoundingSphere(impl_->sphere);
                if (count_ > 0) l->culler.setInstances(impl_->world.data(), count_);
            }
        } else {
            ok = setupCpuLevel(*l->mesh, l->vao, l->instances, max_);
        }
        if (ok) impl_->imp = std::move(l);
        else impl_->impostor = nullptr;
    }
    applyBands();
}

const Impostor* InstanceBatch::impostor() const { return impl_->impostor; }
float InstanceBatch::impostorDistance() const { return impl_->impDist; }
bool InstanceBatch::impostorsActive() const { return impl_->impActive && impl_->imp != nullptr; }

void InstanceBatch::setImpostorsActive(bool on, float distanceScale) {
    on = on && impl_->imp != nullptr;
    distanceScale = std::max(distanceScale, 0.f);
    if (on == impl_->impActive && distanceScale == impl_->impScale) return;
    impl_->impActive = on;
    impl_->impScale = distanceScale;
    applyBands();
}

void InstanceBatch::applyBands() {
    const bool on = impl_->impActive && impl_->imp != nullptr;
    const float d = impl_->impDist * impl_->impScale;
    for (Impl::Level& l : impl_->levels) {
        l.minDist = on ? std::min(l.baseMin, d) : l.baseMin;
        l.maxDist = on ? std::min(l.baseMax, d) : l.baseMax;
        if (path_ == Path::Gpu) l.culler.setDistanceRange(l.minDist, l.maxDist);
    }
    if (impl_->imp) {
        impl_->imp->minDist = d;
        impl_->imp->maxDist = kInf;
        if (path_ == Path::Gpu) impl_->imp->culler.setDistanceRange(d, kInf);
    }
}

void InstanceBatch::drawImpostors() const {
    if (count_ <= 0 || !impl_->imp || !impl_->impActive) return;
    const Impl::Level& l = *impl_->imp;
    if (path_ == Path::Gpu) l.culler.draw();
    else if (path_ == Path::Cpu) drawCpuLevel(*l.mesh, l.vao, static_cast<int>(l.visible.size()));
}

int InstanceBatch::visibleImpostors() {
    if (!impl_->imp || !impl_->impActive) return 0;
    if (path_ == Path::Gpu) return impl_->imp->culler.lastVisibleCount();
    return static_cast<int>(impl_->imp->visible.size());
}

int InstanceBatch::visibleCount(int level) {
    if (level < 0 || level >= levelCount()) return 0;
    Impl::Level& l = impl_->levels[static_cast<std::size_t>(level)];
    if (path_ == Path::Gpu) return l.culler.lastVisibleCount();
    return static_cast<int>(l.visible.size());
}

int InstanceBatch::occludedCount() {
    if (path_ != Path::Gpu) return 0;
    int n = 0;
    for (Impl::Level& l : impl_->levels) n += l.culler.lastOccludedCount();
    if (impl_->imp && impl_->impActive) n += impl_->imp->culler.lastOccludedCount();
    return n;
}

// --- P5 shadow caster culling ---------------------------------------------------------------------

void InstanceBatch::cullShadowSpheres(const fuhgl::math::Mat4& viewProj, const fuhgl::math::Vec3& lightDir,
                                      const fuhgl::math::Mat4* world, int count, const fuhgl::math::Vec4& localSphere,
                                      std::vector<int>& casters) {
    casters.clear();
    const fuhgl::math::Frustum f = fuhgl::math::Frustum::fromViewProj(viewProj);
    for (int i = 0; i < count; ++i) {
        const fuhgl::math::Vec4 s = fuhgl::math::transformSphere(world[i], localSphere);
        bool reach = true;
        // the shadow volume of the sphere: the sphere swept along the light's travel direction.
        // A frustum plane separates it when the sphere is fully outside and the sweep moves
        // away from (or parallel to) that plane.
        for (const fuhgl::math::Plane& p : f.planes) {
            const float d = fuhgl::math::dot(p.n, fuhgl::math::Vec3{s.x, s.y, s.z}) + p.d;
            if (d < -s.w && fuhgl::math::dot(p.n, lightDir) <= 0.f) {
                reach = false;
                break;
            }
        }
        if (reach) casters.push_back(i);
    }
}

void InstanceBatch::cullShadowCasters(const fuhgl::math::Mat4& viewProj, const fuhgl::math::Vec3& lightDir) {
    if (count_ <= 0) return;
    cullShadowSpheres(viewProj, lightDir, impl_->world.data(), count_, impl_->sphere, impl_->shadowTmp);
    applyShadowCasters();
}

fuhgl::render::Mesh* InstanceBatch::selectShadowCastersNear(const fuhgl::math::Vec3& center, float radius, int level) {
    if (count_ <= 0) return nullptr;
    impl_->shadowTmp.clear();
    if (fuhgl::math::length(fuhgl::math::Vec3{bounds_.x, bounds_.y, bounds_.z} - center) <= bounds_.w + radius)
        for (int i = 0; i < count_; ++i) {
            const fuhgl::math::Vec4 s = fuhgl::math::transformSphere(impl_->world[static_cast<std::size_t>(i)], impl_->sphere);
            if (fuhgl::math::length(fuhgl::math::Vec3{s.x, s.y, s.z} - center) <= s.w + radius) impl_->shadowTmp.push_back(i);
        }
    return applyShadowCasters(level);
}

int InstanceBatch::prepareShadowCasters(const fuhgl::math::Mat4& viewProj, const fuhgl::math::Vec3* lightDir) {
    if (lightDir) {
        cullShadowSpheres(viewProj, *lightDir, impl_->world.data(), count_, impl_->sphere, impl_->prepared);
    } else {
        impl_->prepared.resize(static_cast<std::size_t>(count_));
        for (int i = 0; i < count_; ++i) impl_->prepared[static_cast<std::size_t>(i)] = i;
    }
    return static_cast<int>(impl_->prepared.size());
}

fuhgl::render::Mesh* InstanceBatch::selectShadowCastersIn(const fuhgl::math::Mat4& lightViewProj, int level, float minRadius) {
    impl_->shadowTmp.clear();
    const fuhgl::math::Frustum box = fuhgl::math::Frustum::fromViewProj(lightViewProj);
    for (int i : impl_->prepared) {
        const fuhgl::math::Vec4 s = fuhgl::math::transformSphere(impl_->world[static_cast<std::size_t>(i)], impl_->sphere);
        if (s.w >= minRadius && box.containsSphere({s.x, s.y, s.z}, s.w)) impl_->shadowTmp.push_back(i);
    }
    return applyShadowCasters(level);
}

fuhgl::render::Mesh* InstanceBatch::applyShadowCasters(int level) {
    if (impl_->shadowTmp.empty()) {
        if (level <= 0) applyShadowCasters(); // shadowCasterCount() becomes 0
        return nullptr;
    }
    level = std::clamp(level, 0, levelCount() - 1);
    if (level == 0) { // shares the mesh with the lamp shadows
        applyShadowCasters();
        return mesh_;
    }
    Impl::Level& l = impl_->levels[static_cast<std::size_t>(level)];
    if (impl_->shadowTmp != l.casters) {
        l.casters = impl_->shadowTmp;
        impl_->shadowMats.clear();
        for (int i : l.casters) impl_->shadowMats.push_back(impl_->world[static_cast<std::size_t>(i)]);
        l.mesh->setInstanceData(impl_->shadowMats.data(), static_cast<int>(impl_->shadowMats.size()));
    }
    return l.mesh;
}

int InstanceBatch::levelAt(float distance) const {
    int level = 0;
    for (std::size_t i = 0; i < impl_->distances.size(); ++i)
        if (distance >= impl_->distances[i]) level = static_cast<int>(i) + 1;
    return level;
}

void InstanceBatch::applyShadowCasters() {
    if (!impl_->shadowAll && impl_->shadowTmp == impl_->shadowIdx) return; // unchanged: no upload
    impl_->shadowIdx.swap(impl_->shadowTmp);
    impl_->shadowAll = false;
    impl_->shadowMats.clear();
    for (int i : impl_->shadowIdx) impl_->shadowMats.push_back(impl_->world[static_cast<std::size_t>(i)]);
    if (!impl_->shadowMats.empty())
        mesh_->setInstanceData(impl_->shadowMats.data(), static_cast<int>(impl_->shadowMats.size()));
    // (no casters: the instance data stays as is; shadowCasterCount() == 0 -> not drawn)
}

void InstanceBatch::resetShadowCasters() {
    if (impl_->shadowAll || count_ <= 0) return;
    impl_->shadowAll = true;
    impl_->shadowIdx.clear();
    mesh_->setInstanceData(impl_->world.data(), count_);
}

int InstanceBatch::shadowCasterCount() const {
    return impl_->shadowAll ? count_ : static_cast<int>(impl_->shadowIdx.size());
}

int InstanceBatch::visibleCount() {
    if (path_ != Path::Gpu) return visible_;
    int n = 0;
    for (int i = 0; i < levelCount(); ++i) n += visibleCount(i);
    return n;
}

} // namespace fuhglgraphics::render
