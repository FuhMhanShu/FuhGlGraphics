#include "fuhglgraphics/render/voxel_gi.hpp"
#include "fuhglgraphics/shader/embedded_shaders.hpp"
#include "fuhglgraphics/shader/shader_library.hpp"

#include <fuhgl/gl/info.hpp>
#include <fuhgl/gl/loader.hpp>
#include <fuhgl/gl/state.hpp>
#include <fuhgl/render/light.hpp>
#include <fuhgl/render/shadow.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace fuhglgraphics::render {

using fuhgl::math::Vec3;

// --- CPU twins ---------------------------------------------------------------------------------

VoxelGrid voxelGridAround(const Vec3& center, float extent, int resolution) {
    VoxelGrid g;
    g.resolution = std::max(resolution, 1);
    g.voxelSize = std::max(extent, 1e-3f) / static_cast<float>(g.resolution);
    const float half = 0.5f * g.voxelSize * static_cast<float>(g.resolution);
    auto snap = [&](float c) { return std::floor((c - half) / g.voxelSize) * g.voxelSize; };
    g.origin = {snap(center.x), snap(center.y), snap(center.z)};
    return g;
}

bool voxelIndex(const VoxelGrid& g, const Vec3& p, int& x, int& y, int& z) {
    const Vec3 q = (p - g.origin) / g.voxelSize;
    x = static_cast<int>(std::floor(q.x));
    y = static_cast<int>(std::floor(q.y));
    z = static_cast<int>(std::floor(q.z));
    return x >= 0 && y >= 0 && z >= 0 && x < g.resolution && y < g.resolution && z < g.resolution;
}

Vec3 voxelCenter(const VoxelGrid& g, int x, int y, int z) {
    return g.origin + Vec3{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, static_cast<float>(z) + 0.5f} *
                          g.voxelSize;
}

bool voxelGridTouches(const VoxelGrid& g, const fuhgl::math::Vec4& sphere) {
    float away = 0.f;
    const float at[3] = {sphere.x, sphere.y, sphere.z}, low[3] = {g.origin.x, g.origin.y, g.origin.z};
    for (int k = 0; k < 3; ++k) {
        const float d = at[k] - std::clamp(at[k], low[k], low[k] + g.extent());
        away += d * d;
    }
    return away <= sphere.w * sphere.w;
}

std::vector<int> voxelLights(const VoxelGrid& g, const std::vector<fuhgl::render::Light>& lights, int most) {
    std::vector<int> chosen(lights.size());
    for (std::size_t i = 0; i < chosen.size(); ++i) chosen[i] = static_cast<int>(i);
    if (static_cast<int>(lights.size()) <= most) return chosen;
    const float half = 0.5f * g.extent();
    const fuhgl::math::Vec3 middle = g.origin + fuhgl::math::Vec3{half, half, half};
    std::vector<float> away; // from the edge of its reach
    for (const auto& l : lights)
        away.push_back(l.type == fuhgl::render::LightType::Directional || l.range <= 0.f ? -1e9f : fuhgl::math::length(l.position - middle) - l.range);
    std::stable_sort(chosen.begin(), chosen.end(), [&](int a, int b) { return away[static_cast<std::size_t>(a)] < away[static_cast<std::size_t>(b)]; });
    chosen.resize(static_cast<std::size_t>(std::max(most, 0)));
    std::sort(chosen.begin(), chosen.end()); // the same lights in the same places from picture to picture
    return chosen;
}

float voxelEdgeFade(const VoxelGrid& g, const Vec3& p, float band) {
    const float half = 0.5f * g.extent();
    const Vec3 c = g.origin + Vec3{half, half, half};
    const Vec3 d = p - c;
    const float m = std::fmax(std::fabs(d.x), std::fmax(std::fabs(d.y), std::fabs(d.z))) / half; // 0 centre, 1 edge
    const float t = std::clamp((1.f - m) / std::max(band, 1e-4f), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

const std::array<VoxelCone, 6>& voxelDiffuseCones() {
    static const std::array<VoxelCone, 6> cones = [] {
        std::array<VoxelCone, 6> c{};
        const float pi = 3.14159265f;
        c[0] = {{0.f, 0.f, 1.f}, pi / 4.f};
        const float s = std::sin(pi / 3.f), z = std::cos(pi / 3.f); // 60 degrees off the normal
        for (int i = 0; i < 5; ++i) {
            const float a = 2.f * pi * static_cast<float>(i) / 5.f;
            c[static_cast<std::size_t>(i + 1)] = {{s * std::cos(a), s * std::sin(a), z}, 3.f * pi / 20.f};
        }
        return c;
    }();
    return cones;
}

std::vector<float> voxelConeSchedule(float tanHalfAngle, float voxelSize, float maxDist) {
    std::vector<float> t;
    float d = voxelSize;
    while (d < maxDist && t.size() < 64) {
        t.push_back(d);
        const float diam = std::fmax(voxelSize, 2.f * tanHalfAngle * d);
        d += std::fmax(0.5f * diam, 0.5f * voxelSize);
    }
    return t;
}

int voxelMipCount(int resolution) {
    int n = 1;
    while ((resolution >> n) >= 1 && n < 16) ++n;
    return n;
}

// --- GL ----------------------------------------------------------------------------------------

namespace {

constexpr int kPrevUnit = 16;   // compute: previous radiance (sampler), above the renderer's units
constexpr int kShadowUnit = 17; // compute: CSM depth array
constexpr fuhgl::gl::GLbitfield kTextureUpdateBarrier = 0x00000100; // GL_TEXTURE_UPDATE_BARRIER_BIT

bool glReady() {
    if (!fuhgl::gl::isInitialized()) return false;
    const fuhgl::gl::Version v = fuhgl::gl::version();
    if (v.major < 4 || (v.major == 4 && v.minor < 3)) return false;
    const auto& f = fuhgl::gl::functions();
    return f.glDispatchCompute && f.glMemoryBarrier && f.glBindImageTexture;
}

std::string sourceOf(shader::ShaderLibrary& lib, const char* file) {
    bool found = false;
    std::string s = lib.source(file, &found);
    return found ? s : shader::embeddedSource(file);
}

bool make3D(fuhgl::Texture& t, int res, int levels, fuhgl::gl::GLint fmt, bool linear) {
    t = fuhgl::Texture();
    if (!t.create(fuhgl::Texture::Target::Tex3D)) return false;
    t.bind();
    t.texStorage3D(levels, fmt, res, res, res);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, linear ? fuhgl::gl::GL_LINEAR_MIPMAP_LINEAR : fuhgl::gl::GL_NEAREST);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, linear ? fuhgl::gl::GL_LINEAR : fuhgl::gl::GL_NEAREST);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_R, fuhgl::gl::GL_CLAMP_TO_EDGE);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MAX_LEVEL, levels - 1);
    return true;
}

} // namespace

bool VoxelGi::create(int resolution, shader::ShaderLibrary* library, int materialBlockBinding) {
    if (!glReady()) return ready_ = false;
    int res = 16;
    while (res < resolution && res < 256) res *= 2;
    shader::ShaderLibrary& lib = library ? *library : shader::ShaderLibrary::shared();
    if (!programs_) {
        shader::ProgramDesc v;
        v.name = "voxelize";
        v.stages.push_back({shader::Stage::Vertex, sourceOf(lib, "deferred/voxelize.vert"), "deferred/voxelize.vert"});
        v.stages.push_back({shader::Stage::Fragment, sourceOf(lib, "deferred/voxelize.frag"), "deferred/voxelize.frag"});
        shader::ProgramDesc c;
        c.name = "voxel clear";
        c.stages.push_back({shader::Stage::Compute, sourceOf(lib, "deferred/voxel_clear.comp"), "deferred/voxel_clear.comp"});
        shader::ProgramDesc i;
        i.name = "voxel inject";
        i.stages.push_back({shader::Stage::Compute, sourceOf(lib, "deferred/voxel_inject.comp"), "deferred/voxel_inject.comp"});
        programs_ = voxelize_.create() && lib.build(voxelize_, v) && clear_.create() && lib.build(clear_, c) &&
                    inject_.create() && lib.build(inject_, i);
        if (!programs_) return ready_ = false;
        voxelize_.bindUniformBlock("MaterialBlock", static_cast<fuhgl::gl::GLuint>(materialBlockBinding));
    }
    if (ready_ && res == res_) return true;
    res_ = res;
    levels_ = voxelMipCount(res);
    if (!make3D(albedo_, res, 1, fuhgl::gl::GL_RGBA8, false) || !make3D(normal_, res, 1, fuhgl::gl::GL_RGBA8, false) ||
        !make3D(emissive_, res, 1, fuhgl::gl::GL_RGBA16F, false) ||
        !make3D(radiance_[0], res, levels_, fuhgl::gl::GL_RGBA16F, true) ||
        !make3D(radiance_[1], res, levels_, fuhgl::gl::GL_RGBA16F, true))
        return ready_ = false;
    // clear both radiance volumes (all levels) once: the first bounce reads the "previous" one
    for (fuhgl::Texture& r : radiance_) {
        clear_.use();
        int s = res;
        for (int l = 0; l < levels_; ++l) {
            fuhgl::gl::bindImageTexture(2, r.id(), l, true, 0, fuhgl::gl::GL_WRITE_ONLY, fuhgl::gl::GL_RGBA16F);
            clear_.setUniform("uRes", static_cast<float>(s));
            clear_.setUniform("uMode", 1);
            const auto groups = static_cast<fuhgl::gl::GLuint>((s + 3) / 4);
            fuhgl::gl::dispatchCompute(groups, groups, groups);
            s = std::max(s / 2, 1);
        }
    }
    fuhgl::gl::memoryBarrier(fuhgl::gl::GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | fuhgl::gl::GL_TEXTURE_FETCH_BARRIER_BIT);
    dummyTarget_ = fuhgl::Texture();
    if (!dummyTarget_.create(fuhgl::Texture::Target::Tex2D)) return ready_ = false;
    dummyTarget_.bind();
    dummyTarget_.texStorage2D(1, fuhgl::gl::GL_RGBA8, res, res);
    fbo_ = fuhgl::Framebuffer();
    if (!fbo_.create()) return ready_ = false;
    fbo_.bind();
    fbo_.attachTexture2D(0u, dummyTarget_);
    const bool complete = fbo_.isComplete();
    fuhgl::Framebuffer::unbind();
    injected_ = false;
    return ready_ = complete;
}

fuhgl::Program& VoxelGi::beginVoxelize(const VoxelGrid& grid) {
    grid_ = grid;
    grid_.resolution = res_;
    // clear albedo / normal / emissive
    clear_.use();
    clear_.setUniform("uRes", static_cast<float>(res_));
    clear_.setUniform("uMode", 0);
    fuhgl::gl::bindImageTexture(0, albedo_.id(), 0, true, 0, fuhgl::gl::GL_WRITE_ONLY, fuhgl::gl::GL_RGBA8);
    fuhgl::gl::bindImageTexture(1, normal_.id(), 0, true, 0, fuhgl::gl::GL_WRITE_ONLY, fuhgl::gl::GL_RGBA8);
    fuhgl::gl::bindImageTexture(2, emissive_.id(), 0, true, 0, fuhgl::gl::GL_WRITE_ONLY, fuhgl::gl::GL_RGBA16F);
    const auto groups = static_cast<fuhgl::gl::GLuint>((res_ + 3) / 4);
    fuhgl::gl::dispatchCompute(groups, groups, groups);
    fuhgl::gl::memoryBarrier(fuhgl::gl::GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    // rasterization state: one pixel per voxel column, every triangle, no depth
    fbo_.bind();
    fuhgl::gl::viewport(0, 0, res_, res_);
    fuhgl::gl::disable(fuhgl::gl::Cap::DepthTest);
    fuhgl::gl::disable(fuhgl::gl::Cap::CullFace);
    fuhgl::gl::disable(fuhgl::gl::Cap::Blend);
    fuhgl::gl::colorMask(false, false, false, false);
    fuhgl::gl::depthMask(false);
    voxelize_.use();
    voxelize_.setUniform("uVoxGrid", fuhgl::math::Vec4(grid_.origin.x, grid_.origin.y, grid_.origin.z, grid_.extent()));
    voxelize_.setUniform("uVoxRes", static_cast<float>(res_));
    fuhgl::gl::bindImageTexture(0, albedo_.id(), 0, true, 0, fuhgl::gl::GL_WRITE_ONLY, fuhgl::gl::GL_RGBA8);
    fuhgl::gl::bindImageTexture(1, normal_.id(), 0, true, 0, fuhgl::gl::GL_WRITE_ONLY, fuhgl::gl::GL_RGBA8);
    fuhgl::gl::bindImageTexture(2, emissive_.id(), 0, true, 0, fuhgl::gl::GL_WRITE_ONLY, fuhgl::gl::GL_RGBA16F);
    return voxelize_;
}

void VoxelGi::setAxis(int axis) { voxelize_.setUniform("uVoxAxis", std::clamp(axis, 0, 2)); }

void VoxelGi::endVoxelize() {
    fuhgl::gl::memoryBarrier(fuhgl::gl::GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | fuhgl::gl::GL_TEXTURE_FETCH_BARRIER_BIT);
    fuhgl::gl::colorMask(true, true, true, true);
    fuhgl::gl::depthMask(true);
    fuhgl::gl::enable(fuhgl::gl::Cap::DepthTest);
    fuhgl::gl::enable(fuhgl::gl::Cap::CullFace);
    fuhgl::Framebuffer::unbind();
}

void VoxelGi::inject(const InjectInputs& in) {
    if (!ready_ || !in.settings) return;
    const VoxelGiSettings& st = *in.settings;
    const int next = 1 - cur_;
    inject_.use();
    // previous radiance (bounce) as the cone-traced volume
    radiance_[cur_].bind(fuhgl::gl::GL_TEXTURE0 + kPrevUnit);
    inject_.setUniform(inject_.uniformLocation("uVxRadiance"), kPrevUnit);
    inject_.setUniform("uVxGrid", fuhgl::math::Vec4(grid_.origin.x, grid_.origin.y, grid_.origin.z, grid_.extent()));
    inject_.setUniform("uVxParams", fuhgl::math::Vec4(grid_.voxelSize, std::max(st.coneAperture, 0.05f),
                                                      std::max(st.maxDistance, 0.05f) * grid_.extent(), 1.f));
    inject_.setUniform("uVxLevels", static_cast<float>(levels_));
    inject_.setUniform("uVoxRes", static_cast<float>(res_));
    inject_.setUniform("uBounce", injected_ ? std::clamp(st.bounce, 0.f, 1.f) : 0.f);
    inject_.setUniform("uAmbientInject", in.ambient * std::max(st.ambientInject, 0.f));
    // lights (packed like the lighting pass, at most 16)
    constexpr int kMax = 16;
    fuhgl::math::Vec4 pi[kMax], col[kMax], dt[kMax], p0[kMax], p1[kMax];
    int n = 0, shadowLight = -1;
    if (in.lights)
        for (const int index : voxelLights(grid_, *in.lights, kMax)) {
            const fuhgl::render::Light& l = (*in.lights)[static_cast<std::size_t>(index)];
            if (index == in.shadowLight) shadowLight = n;
            const float type = l.type == fuhgl::render::LightType::Directional ? 1.f
                               : l.type == fuhgl::render::LightType::Spot      ? 2.f
                                                                               : 0.f;
            pi[n] = {l.position.x, l.position.y, l.position.z, l.intensity};
            col[n] = {l.color.x, l.color.y, l.color.z, 0.f};
            dt[n] = {l.direction.x, l.direction.y, l.direction.z, type};
            p0[n] = {l.attenuationConstant, l.attenuationLinear, l.attenuationQuadratic, l.range};
            p1[n] = {std::cos(l.coneInner), std::cos(l.coneOuter), 0.f, 0.f};
            ++n;
        }
    inject_.setUniform(inject_.uniformLocation("uLightCount"), n);
    if (n > 0) {
        for (int k = 0; k < n; ++k) { // (no vec4-array setter: one element at a time)
            const std::string ix = "[" + std::to_string(k) + "]";
            inject_.setUniform(("uLightPI" + ix).c_str(), pi[k]);
            inject_.setUniform(("uLightColor" + ix).c_str(), col[k]);
            inject_.setUniform(("uLightDT" + ix).c_str(), dt[k]);
            inject_.setUniform(("uLightP0" + ix).c_str(), p0[k]);
            inject_.setUniform(("uLightP1" + ix).c_str(), p1[k]);
        }
    }
    const bool shadow = in.cascades && in.cascades->cascadeCount() > 0 && shadowLight >= 0;
    inject_.setUniform(inject_.uniformLocation("uShadowLight"), shadow ? shadowLight : -1);
    inject_.setUniform(inject_.uniformLocation("uShadowMapArray"), kShadowUnit);
    if (shadow) {
        fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + kShadowUnit);
        fuhgl::gl::functions().glBindTexture(fuhgl::gl::GL_TEXTURE_2D_ARRAY, in.cascades->textureId());
        inject_.setUniform(inject_.uniformLocation("uCascadeCount"), in.cascades->cascadeCount());
        inject_.setUniform(inject_.uniformLocation("uLightVPs"), in.cascades->cascadeCount(), &in.cascades->cascadeVP(0));
    }
    fuhgl::gl::bindImageTexture(0, albedo_.id(), 0, true, 0, fuhgl::gl::GL_READ_ONLY, fuhgl::gl::GL_RGBA8);
    fuhgl::gl::bindImageTexture(1, normal_.id(), 0, true, 0, fuhgl::gl::GL_READ_ONLY, fuhgl::gl::GL_RGBA8);
    fuhgl::gl::bindImageTexture(2, emissive_.id(), 0, true, 0, fuhgl::gl::GL_READ_ONLY, fuhgl::gl::GL_RGBA16F);
    fuhgl::gl::bindImageTexture(3, radiance_[next].id(), 0, true, 0, fuhgl::gl::GL_WRITE_ONLY, fuhgl::gl::GL_RGBA16F);
    const auto groups = static_cast<fuhgl::gl::GLuint>((res_ + 3) / 4);
    fuhgl::gl::dispatchCompute(groups, groups, groups);
    fuhgl::gl::memoryBarrier(fuhgl::gl::GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | fuhgl::gl::GL_TEXTURE_FETCH_BARRIER_BIT |
                             kTextureUpdateBarrier);
    radiance_[next].bind();
    radiance_[next].generateMipmap();
    cur_ = next;
    injected_ = true;
}

std::vector<float> VoxelGi::readRadiance(int level) const {
    if (!ready_ || level < 0 || level >= levels_) return {};
    const int s = std::max(res_ >> level, 1);
    std::vector<float> out(static_cast<std::size_t>(s) * s * s * 4);
    radiance_[cur_].bind();
    fuhgl::gl::getTexImage(fuhgl::gl::GL_TEXTURE_3D, level, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_FLOAT, out.data());
    return out;
}

std::vector<float> VoxelGi::readAlbedo() const {
    if (!ready_) return {};
    std::vector<float> out(static_cast<std::size_t>(res_) * res_ * res_ * 4);
    albedo_.bind();
    fuhgl::gl::getTexImage(fuhgl::gl::GL_TEXTURE_3D, 0, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_FLOAT, out.data());
    return out;
}

} // namespace fuhglgraphics::render
