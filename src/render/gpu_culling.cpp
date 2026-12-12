#include "fuhglgraphics/render/gpu_culling.hpp"
#include "fuhglgraphics/shader/embedded_shaders.hpp"
#include "fuhglgraphics/shader/shader_library.hpp"

#include <fuhgl/gl/info.hpp>
#include <fuhgl/gl/loader.hpp>
#include <fuhgl/gl/state.hpp>
#include <fuhgl/math/frustum.hpp>
#include <fuhgl/render/mesh.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace fuhglgraphics::render {

namespace {

// texture unit for the depth / Hi-Z samplers of the compute passes: above every unit the
// renderer binds (FuhGLCore reserves 0..15), so no cached binding goes stale
constexpr int kHiZUnit = 16;

// std430 Item { mat4 model; vec4 sphere; }
struct CullItem {
    float model[16];
    float sphere[4];
};
static_assert(sizeof(CullItem) == 80, "CullItem must match the std430 Item layout");
constexpr int kCmdBytes = 32;       // command (5 uint) + visible counter [5] + occluded counter [6]
constexpr int kVisibleOffset = 20;
constexpr int kOccludedOffset = 24;

bool computeAvailable() {
    if (!fuhgl::gl::isInitialized()) return false;
    const fuhgl::gl::Version v = fuhgl::gl::version();
    if (v.major < 4 || (v.major == 4 && v.minor < 3)) return false;
    const auto& f = fuhgl::gl::functions();
    return f.glDispatchCompute && f.glMemoryBarrier && f.glBindImageTexture && f.glShaderStorageBlockBinding;
}

bool buildCompute(fuhgl::Program& prog, const char* name, const char* file, shader::ShaderLibrary* library) {
    shader::ShaderLibrary& lib = library ? *library : shader::ShaderLibrary::shared();
    bool found = false;
    std::string src = lib.source(file, &found);
    if (!found) src = shader::embeddedSource(file);
    shader::ProgramDesc d;
    d.name = name;
    d.stages.push_back({shader::Stage::Compute, src, file});
    return prog.create() && lib.build(prog, d);
}

// shared by the GPU shader and the CPU twin: integer texel rectangle at level 0 -> level
int selectLevel(int x0, int y0, int x1, int y1, int levels) {
    int L = 0;
    while (L < levels - 1 && ((x1 >> L) - (x0 >> L) > 1 || (y1 >> L) - (y0 >> L) > 1)) ++L;
    return L;
}

} // namespace

// --- HiZPyramid ----------------------------------------------------------------------------------

int HiZPyramid::levelCount(int width, int height) {
    int n = 1;
    while (width > 1 || height > 1) {
        width = std::max(width / 2, 1);
        height = std::max(height / 2, 1);
        ++n;
    }
    return n;
}

bool HiZPyramid::create(int width, int height, shader::ShaderLibrary* library) {
    if (width <= 0 || height <= 0 || !computeAvailable()) return ready_ = false;
    if (!progReady_) {
        progReady_ = buildCompute(prog_, "hiz build", "deferred/hiz_build.comp", library);
        if (!progReady_) return ready_ = false;
    }
    if (ready_ && width == width_ && height == height_) return true;
    width_ = width;
    height_ = height;
    levels_ = levelCount(width, height);
    tex_ = fuhgl::Texture();
    if (!tex_.create(fuhgl::Texture::Target::Tex2D)) return ready_ = false;
    tex_.bind();
    tex_.texStorage2D(levels_, fuhgl::gl::GL_R32F, width, height);
    tex_.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_NEAREST_MIPMAP_NEAREST);
    tex_.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_NEAREST);
    tex_.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
    tex_.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
    return ready_ = true;
}

void HiZPyramid::build(const fuhgl::Texture& depth) {
    if (!ready_) return;
    prog_.use();
    depth.bind(fuhgl::gl::GL_TEXTURE0 + kHiZUnit);
    prog_.setUniform("uDepth", kHiZUnit);
    int sw = width_, sh = height_;
    for (int L = 0; L < levels_; ++L) {
        const int dw = L == 0 ? width_ : std::max(sw / 2, 1);
        const int dh = L == 0 ? height_ : std::max(sh / 2, 1);
        prog_.setUniform("uFirst", L == 0 ? 1 : 0);
        prog_.setUniform("uSrcSizeF", fuhgl::math::Vec2(static_cast<float>(sw), static_cast<float>(sh)));
        prog_.setUniform("uDstSizeF", fuhgl::math::Vec2(static_cast<float>(dw), static_cast<float>(dh)));
        // level 0 reads the sampler; bind level 0 as the (unused) source to keep the unit valid
        fuhgl::gl::bindImageTexture(0, tex_.id(), L == 0 ? 0 : L - 1, false, 0, fuhgl::gl::GL_READ_ONLY,
                                    fuhgl::gl::GL_R32F);
        fuhgl::gl::bindImageTexture(1, tex_.id(), L, false, 0, fuhgl::gl::GL_WRITE_ONLY, fuhgl::gl::GL_R32F);
        fuhgl::gl::dispatchCompute(static_cast<fuhgl::gl::GLuint>((dw + 7) / 8),
                                   static_cast<fuhgl::gl::GLuint>((dh + 7) / 8), 1);
        fuhgl::gl::memoryBarrier(fuhgl::gl::GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
        sw = dw;
        sh = dh;
    }
    fuhgl::gl::memoryBarrier(fuhgl::gl::GL_TEXTURE_FETCH_BARRIER_BIT);
}

std::vector<float> HiZPyramid::readLevel(int level) const {
    if (!ready_ || level < 0 || level >= levels_) return {};
    int w = width_, h = height_;
    for (int i = 0; i < level; ++i) {
        w = std::max(w / 2, 1);
        h = std::max(h / 2, 1);
    }
    std::vector<float> out(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    tex_.bind();
    fuhgl::gl::getTexImage(fuhgl::gl::GL_TEXTURE_2D, level, fuhgl::gl::GL_RED, fuhgl::gl::GL_FLOAT, out.data());
    return out;
}

HiZCpu hizBuildCpu(const float* depth, int width, int height) {
    HiZCpu z;
    if (!depth || width <= 0 || height <= 0) return z;
    z.levels.emplace_back(depth, depth + static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    z.w.push_back(width);
    z.h.push_back(height);
    while (z.w.back() > 1 || z.h.back() > 1) {
        const int sw = z.w.back(), sh = z.h.back();
        const int dw = std::max(sw / 2, 1), dh = std::max(sh / 2, 1);
        const std::vector<float>& src = z.levels.back();
        std::vector<float> dst(static_cast<std::size_t>(dw) * static_cast<std::size_t>(dh));
        for (int y = 0; y < dh; ++y)
            for (int x = 0; x < dw; ++x) {
                const int ex = (x == dw - 1 && (sw & 1)) ? 2 : 1;
                const int ey = (y == dh - 1 && (sh & 1)) ? 2 : 1;
                float m = 0.f;
                for (int j = 0; j <= ey; ++j)
                    for (int i = 0; i <= ex; ++i) {
                        const int sx = std::min(2 * x + i, sw - 1), sy = std::min(2 * y + j, sh - 1);
                        m = std::max(m, src[static_cast<std::size_t>(sy) * sw + sx]);
                    }
                dst[static_cast<std::size_t>(y) * dw + x] = m;
            }
        z.levels.push_back(std::move(dst));
        z.w.push_back(dw);
        z.h.push_back(dh);
    }
    return z;
}

bool hizSphereVisible(const fuhgl::math::Vec4& s, const fuhgl::math::Mat4& viewProj, const HiZCpu& hiz) {
    if (hiz.levels.empty()) return true;
    float lox = 1e30f, loy = 1e30f, hix = -1e30f, hiy = -1e30f, zmin = 1e30f;
    for (int k = 0; k < 8; ++k) {
        const fuhgl::math::Vec4 p{s.x + ((k & 1) ? s.w : -s.w), s.y + ((k & 2) ? s.w : -s.w),
                                  s.z + ((k & 4) ? s.w : -s.w), 1.f};
        const fuhgl::math::Vec4 cl = viewProj * p;
        if (cl.w <= 1e-4f) return true;
        const float nx = cl.x / cl.w, ny = cl.y / cl.w, nz = cl.z / cl.w;
        lox = std::min(lox, nx);
        loy = std::min(loy, ny);
        hix = std::max(hix, nx);
        hiy = std::max(hiy, ny);
        zmin = std::min(zmin, nz);
    }
    if (zmin <= -1.f) return true;
    const float dmin = zmin * 0.5f + 0.5f;
    const float W = static_cast<float>(hiz.w[0]), H = static_cast<float>(hiz.h[0]);
    auto texel = [](float ndc, float size) {
        return static_cast<int>(std::clamp(std::floor((ndc * 0.5f + 0.5f) * size), 0.f, size - 1.f));
    };
    const int x0 = texel(lox, W), y0 = texel(loy, H), x1 = texel(hix, W), y1 = texel(hiy, H);
    const int L = selectLevel(x0, y0, x1, y1, static_cast<int>(hiz.levels.size()));
    const int w = hiz.w[static_cast<std::size_t>(L)], h = hiz.h[static_cast<std::size_t>(L)];
    const int ax = std::min(x0 >> L, w - 1), ay = std::min(y0 >> L, h - 1);
    const int bx = std::min(x1 >> L, w - 1), by = std::min(y1 >> L, h - 1);
    float dmax = 0.f;
    const std::vector<float>& lv = hiz.levels[static_cast<std::size_t>(L)];
    for (int y = ay; y <= by; ++y)
        for (int x = ax; x <= bx; ++x) dmax = std::max(dmax, lv[static_cast<std::size_t>(y) * w + x]);
    return !(dmin > dmax);
}

// --- GpuInstanceCuller -----------------------------------------------------------------------------

bool GpuInstanceCuller::create(int maxInstances, shader::ShaderLibrary* library) {
    ready_ = false;
    if (maxInstances <= 0 || !computeAvailable()) return false;
    if (!buildCompute(prog_, "instance cull", "deferred/cull_instances.comp", library)) return false;
    prog_.bindShaderStorageBlock("Items", 0);
    prog_.bindShaderStorageBlock("Models", 1);
    prog_.bindShaderStorageBlock("Cmd", 2);
    max_ = maxInstances;
    count_ = 0;
    if (!items_.create(fuhgl::Buffer::Target::ShaderStorage) || !models_.create(fuhgl::Buffer::Target::ShaderStorage) ||
        !cmd_.create(fuhgl::Buffer::Target::DrawIndirect))
        return false;
    items_.bind();
    items_.setData(static_cast<fuhgl::gl::GLsizeiptr>(max_) * sizeof(CullItem), nullptr, fuhgl::Buffer::Usage::DynamicDraw);
    models_.bind();
    models_.setData(static_cast<fuhgl::gl::GLsizeiptr>(max_) * 64, nullptr, fuhgl::Buffer::Usage::DynamicDraw);
    const unsigned zeros[kCmdBytes / 4] = {};
    cmd_.bind();
    cmd_.setData(kCmdBytes, zeros, fuhgl::Buffer::Usage::DynamicDraw);
    return ready_ = true;
}

void GpuInstanceCuller::setMesh(const fuhgl::render::Mesh& mesh) {
    if (!ready_) return;
    vertexCount_ = mesh.vertexCount();
    indexCount_ = mesh.indexCount();
    indexType_ = mesh.indexType();
    sphere_ = mesh.boundingSphere();
    unsigned cmd[5] = {static_cast<unsigned>(indexCount_ > 0 ? indexCount_ : vertexCount_), 0u, 0u, 0u, 0u};
    cmd_.bind();
    cmd_.setSubData(0, indexCount_ > 0 ? 20 : 16, cmd);
    constexpr fuhgl::gl::GLsizei stride = fuhgl::render::MeshData::kVertexBytes;
    vao_ = fuhgl::VertexArray();
    vao_.create();
    vao_.bind();
    mesh.vertexBuffer().bind();
    vao_.setAttrib(0, 3, fuhgl::gl::GL_FLOAT, false, stride, 0);
    vao_.setAttrib(1, 3, fuhgl::gl::GL_FLOAT, false, stride, 3 * sizeof(float));
    vao_.setAttrib(2, 3, fuhgl::gl::GL_FLOAT, false, stride, 6 * sizeof(float));
    vao_.setAttrib(3, 2, fuhgl::gl::GL_FLOAT, false, stride, 9 * sizeof(float));
    if (indexCount_ > 0) vao_.setElementBuffer(mesh.indexBuffer());
    // the models SSBO is also the instance attribute source (bound explicitly as ARRAY_BUFFER)
    fuhgl::gl::functions().glBindBuffer(fuhgl::gl::GL_ARRAY_BUFFER, models_.id());
    for (fuhgl::gl::GLuint i = 0; i < 4; ++i) {
        vao_.setAttrib(4 + i, 4, fuhgl::gl::GL_FLOAT, false, 64, static_cast<fuhgl::gl::GLintptr>(i * 16));
        vao_.setDivisor(4 + i, 1);
    }
    fuhgl::VertexArray::unbind();
}

void GpuInstanceCuller::setInstances(const fuhgl::math::Mat4* models, int count) {
    if (!ready_) return;
    count_ = models ? std::clamp(count, 0, max_) : 0;
    if (count_ <= 0) return;
    std::vector<CullItem> items(static_cast<std::size_t>(count_));
    for (int i = 0; i < count_; ++i) {
        std::memcpy(items[static_cast<std::size_t>(i)].model, models[i].data(), sizeof(CullItem::model));
        const float sp[4] = {sphere_.x, sphere_.y, sphere_.z, sphere_.w};
        std::memcpy(items[static_cast<std::size_t>(i)].sphere, sp, sizeof(sp));
    }
    items_.bind();
    items_.setSubData(0, static_cast<fuhgl::gl::GLsizeiptr>(count_) * sizeof(CullItem), items.data());
}

void GpuInstanceCuller::cull(const fuhgl::math::Mat4& viewProj, const fuhgl::math::Vec3& cameraPos,
                             const HiZPyramid* hiz) {
    if (!ready_) return;
    const unsigned zero[2] = {0u, 0u};
    cmd_.bind();
    cmd_.setSubData(4, 4, zero);                  // instanceCount
    cmd_.setSubData(kVisibleOffset, 8, zero);     // visible + occluded counters
    if (count_ <= 0) return;
    const fuhgl::math::Frustum f = fuhgl::math::Frustum::fromViewProj(viewProj);
    prog_.use();
    for (int p = 0; p < 6; ++p) {
        const std::string name = "uPlanes[" + std::to_string(p) + "]";
        prog_.setUniform(name.c_str(), fuhgl::math::Vec4(f.planes[p].n.x, f.planes[p].n.y, f.planes[p].n.z, f.planes[p].d));
    }
    prog_.setUniform("uItemCount", static_cast<unsigned>(count_));
    prog_.setUniform("uCamPos", cameraPos);
    prog_.setUniform("uDistRange", fuhgl::math::Vec2(minDist_, maxDist_));
    const bool occl = hiz && hiz->ready();
    prog_.setUniform("uHiZOn", occl ? 1 : 0);
    prog_.setUniform("uHiZ", kHiZUnit);
    if (occl) {
        hiz->texture().bind(fuhgl::gl::GL_TEXTURE0 + kHiZUnit);
        prog_.setUniform("uHiZSize", fuhgl::math::Vec2(static_cast<float>(hiz->width()), static_cast<float>(hiz->height())));
        prog_.setUniform("uHiZLevels", hiz->levels());
        prog_.setUniform("uViewProj", viewProj);
    }
    items_.bindBase(0);
    models_.bindBase(1);
    fuhgl::gl::functions().glBindBufferBase(fuhgl::gl::GL_SHADER_STORAGE_BUFFER, 2, cmd_.id());
    fuhgl::gl::dispatchCompute(static_cast<fuhgl::gl::GLuint>((count_ + 63) / 64), 1, 1);
    fuhgl::gl::memoryBarrier(fuhgl::gl::GL_COMMAND_BARRIER_BIT | fuhgl::gl::GL_SHADER_STORAGE_BARRIER_BIT |
                             fuhgl::gl::GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT);
}

void GpuInstanceCuller::draw() const {
    if (!ready_ || count_ <= 0) return;
    vao_.bind();
    cmd_.bind();
    if (indexCount_ > 0)
        fuhgl::gl::drawElementsIndirect(fuhgl::gl::Primitive::Triangles, indexType_, nullptr);
    else
        fuhgl::gl::drawArraysIndirect(fuhgl::gl::Primitive::Triangles, nullptr);
    fuhgl::VertexArray::unbind();
}

int GpuInstanceCuller::lastVisibleCount() {
    if (!ready_) return 0;
    unsigned v = 0;
    cmd_.bind();
    cmd_.getSubData(kVisibleOffset, 4, &v);
    return static_cast<int>(v);
}

int GpuInstanceCuller::lastOccludedCount() {
    if (!ready_) return 0;
    unsigned v = 0;
    cmd_.bind();
    cmd_.getSubData(kOccludedOffset, 4, &v);
    return static_cast<int>(v);
}

} // namespace fuhglgraphics::render
