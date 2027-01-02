#include "fuhglgraphics/render/material_block.hpp"

#include <fuhgl/gl/buffer.hpp>
#include <fuhgl/gl/loader.hpp>
#include <fuhgl/render/material.hpp>

#include <cstring>

namespace fuhglgraphics::render {

const char* const kMaterialBlockGlsl = R"GLSL(
layout(std140) uniform MaterialBlock {
    vec4 mBaseColor;  // rgb albedo, a opacity
    vec4 mEmissive;   // rgb emission
    vec4 mPbr;        // metallic, roughness, ao, parallaxScale
    ivec4 mFlags;     // useAlbedoTex, useNormalMap, useHeightMap, parallaxLayers
    vec4 mOptics;     // transmission, ior, alpha cutoff, maps (1 emissive, 2 ao/roughness/metallic)
    vec4 mCustom;     // free parameters
};
#define uAlbedo mBaseColor.rgb
#define uEmissive mEmissive.rgb
#define uMetallic mPbr.x
#define uRoughness mPbr.y
#define uAo mPbr.z
#define uParallaxScale mPbr.w
#define uUseTex mFlags.x
#define uUseNormalMap mFlags.y
#define uUseHeightMap mFlags.z
#define uParallaxLayers mFlags.w
#define uAlphaCutoff mOptics.z
#define uMaterialMaps int(mOptics.w + 0.5)
)GLSL";

MaterialBlock materialBlockFrom(const fuhgl::render::Material* m) {
    MaterialBlock b;
    if (!m || !m->builtinShader) return b;
    b.baseColor[0] = m->albedo.x;
    b.baseColor[1] = m->albedo.y;
    b.baseColor[2] = m->albedo.z;
    b.emissive[0] = m->emissive.x;
    b.emissive[1] = m->emissive.y;
    b.emissive[2] = m->emissive.z;
    b.pbr[0] = m->metallic;
    b.pbr[1] = m->roughness;
    b.pbr[2] = m->ao;
    b.pbr[3] = m->heightMap ? m->parallaxScale : 0.f;
    b.flags[0] = m->albedoTexture ? 1 : 0;
    b.flags[1] = m->normalMap ? 1 : 0;
    b.flags[2] = m->heightMap ? 1 : 0;
    b.flags[3] = m->heightMap ? m->parallaxLayers : 1;
    b.optics[2] = m->albedoTexture ? m->alphaCutoff : 0.f;
    b.optics[3] = (m->emissiveMap ? 1.f : 0.f) + (m->surfaceMap ? 2.f : 0.f);
    return b;
}

bool operator==(const MaterialBlock& a, const MaterialBlock& b) { return std::memcmp(&a, &b, sizeof(MaterialBlock)) == 0; }

MaterialBlock MaterialInstance::blockFor(const fuhgl::render::Material* fallbackBase) const {
    MaterialBlock b = materialBlockFrom(base ? base : fallbackBase);
    if (set.baseColor)
        for (int i = 0; i < 4; ++i) b.baseColor[i] = baseColor[static_cast<std::size_t>(i)];
    if (set.emissive)
        for (int i = 0; i < 3; ++i) b.emissive[i] = emissive[static_cast<std::size_t>(i)];
    if (set.metallic) b.pbr[0] = metallic;
    if (set.roughness) b.pbr[1] = roughness;
    if (set.ao) b.pbr[2] = ao;
    if (set.transmission) b.optics[0] = transmission;
    if (set.ior) b.optics[1] = ior;
    if (set.custom)
        for (int i = 0; i < 4; ++i) b.custom[i] = custom[static_cast<std::size_t>(i)];
    return b;
}

// --- buffer ---------------------------------------------------------------------------------

struct MaterialBlockBuffer::Impl {
    fuhgl::Buffer ubo;
    bool created = false;
};

MaterialBlockBuffer::MaterialBlockBuffer() : impl_(std::make_unique<Impl>()) { begin(); }
MaterialBlockBuffer::~MaterialBlockBuffer() = default;
MaterialBlockBuffer::MaterialBlockBuffer(MaterialBlockBuffer&&) noexcept = default;
MaterialBlockBuffer& MaterialBlockBuffer::operator=(MaterialBlockBuffer&&) noexcept = default;

bool MaterialBlockBuffer::create() {
    auto& f = fuhgl::gl::functions();
    fuhgl::gl::GLint align = 0;
    if (f.glGetIntegerv) f.glGetIntegerv(0x8A34 /*GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT*/, &align);
    const std::size_t a = align > 0 ? static_cast<std::size_t>(align) : 256u;
    stride_ = (sizeof(MaterialBlock) + a - 1) / a * a;
    impl_->created = impl_->ubo.create(fuhgl::Buffer::Target::Uniform);
    capacity_ = 0;
    return impl_->created;
}

void MaterialBlockBuffer::begin() {
    blocks_.clear();
    slots_.clear();
    blocks_.push_back(MaterialBlock{}); // slot 0: neutral default (non-preset materials)
}

int MaterialBlockBuffer::slotFor(const fuhgl::render::Material* material) {
    if (!material || !material->builtinShader) return 0;
    const auto it = slots_.find(material);
    if (it != slots_.end()) return it->second;
    blocks_.push_back(materialBlockFrom(material));
    const int s = static_cast<int>(blocks_.size()) - 1;
    slots_.emplace(material, s);
    return s;
}

int MaterialBlockBuffer::slotFor(const MaterialInstance* instance, const fuhgl::render::Material* fallbackBase) {
    if (!instance) return slotFor(fallbackBase);
    if (!instance->base) return slotFor(instance->blockFor(fallbackBase));
    const auto it = slots_.find(instance);
    if (it != slots_.end()) return it->second;
    blocks_.push_back(instance->block());
    const int s = static_cast<int>(blocks_.size()) - 1;
    slots_.emplace(instance, s);
    return s;
}

int MaterialBlockBuffer::slotFor(const MaterialBlock& block) {
    blocks_.push_back(block);
    return static_cast<int>(blocks_.size()) - 1;
}

void MaterialBlockBuffer::upload() {
    uploaded_ = 0;
    if (!impl_->created) return;
    const std::size_t bytes = blocks_.size() * stride_;
    staging_.assign(bytes, 0);
    for (std::size_t i = 0; i < blocks_.size(); ++i) std::memcpy(&staging_[i * stride_], &blocks_[i], sizeof(MaterialBlock));
    if (bytes > capacity_) {
        capacity_ = bytes * 2; // grow geometrically
    }
    // orphan + fill: the driver never has to wait for last frame's draws
    // (fuhgl::Buffer::setData/setSubData act on the buffer bound to the target -> bind first)
    impl_->ubo.bind();
    impl_->ubo.setData(static_cast<fuhgl::gl::GLsizeiptr>(capacity_), nullptr, fuhgl::Buffer::Usage::DynamicDraw);
    impl_->ubo.setSubData(0, static_cast<fuhgl::gl::GLsizeiptr>(bytes), staging_.data());
    uploaded_ = bytes;
}

void MaterialBlockBuffer::bind(int slot) const {
    if (!impl_->created || slot < 0 || slot >= static_cast<int>(blocks_.size())) return;
    impl_->ubo.bindRange(kMaterialBlockBinding, static_cast<fuhgl::gl::GLintptr>(static_cast<std::size_t>(slot) * stride_),
                         static_cast<fuhgl::gl::GLsizeiptr>(sizeof(MaterialBlock)));
}

} // namespace fuhglgraphics::render
