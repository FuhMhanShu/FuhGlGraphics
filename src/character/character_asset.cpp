// Character pipeline, step 1: asset data helpers (dual quaternions, bind data, texture
// budgets, lookups). Pure CPU.

#include <fuhglgraphics/character/character_asset.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::character {

using fuhgl::math::Mat4;
using fuhgl::math::Quat;
using fuhgl::math::Vec3;

namespace {

Quat qadd(const Quat& a, const Quat& b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }

} // namespace

// --- DualQuat ---------------------------------------------------------------------------

DualQuat DualQuat::fromRotationTranslation(const Quat& r, const Vec3& t) {
    DualQuat d;
    d.real = fuhgl::math::normalize(r);
    d.dual = (Quat{t.x, t.y, t.z, 0.f} * d.real) * 0.5f;
    return d;
}

DualQuat DualQuat::operator*(const DualQuat& b) const {
    DualQuat o;
    o.real = real * b.real;
    o.dual = qadd(real * b.dual, dual * b.real);
    return o;
}

Vec3 DualQuat::translation() const {
    const Quat t = (dual * fuhgl::math::conjugate(real)) * 2.f;
    return {t.x, t.y, t.z};
}

Vec3 DualQuat::transformPoint(const Vec3& p) const { return real * p + translation(); }

Mat4 DualQuat::toMat4() const {
    return fuhgl::math::translate(translation()) * fuhgl::math::toMat4(real);
}

// --- MeshStreams ------------------------------------------------------------------------

void MeshStreams::resize(std::uint32_t n) {
    vertexCount = n;
    px.resize(n); py.resize(n); pz.resize(n);
    nx.resize(n); ny.resize(n); nz.resize(n);
    tangent.resize(n);
    uv.resize(n);
    color.resize(n);
    skin.resize(n);
    material.resize(n);
    region.resize(n);
    wrinkleMask0.resize(n);
    wrinkleMask1.resize(n);
    surface.resize(n);
}

// --- SkeletonData -----------------------------------------------------------------------

int SkeletonData::find(const std::string& name) const {
    for (std::size_t i = 0; i < names.size(); ++i)
        if (names[i] == name) return static_cast<int>(i);
    return -1;
}

void SkeletonData::updateBindData() {
    const std::size_t n = bindPos.size();
    bindLocal.resize(n);
    inverseBind.resize(n);
    inverseBindDQ.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        const int p = parent[i];
        bindLocal[i] = p >= 0 ? bindPos[i] - bindPos[static_cast<std::size_t>(p)] : bindPos[i];
        inverseBind[i] = fuhgl::math::translate(bindPos[i] * -1.f);
        inverseBindDQ[i] = DualQuat::fromRotationTranslation(Quat{}, bindPos[i] * -1.f);
    }
}

// --- materials --------------------------------------------------------------------------

std::uint64_t textureBytes(const TextureDesc& t) {
    std::uint64_t total = 0;
    std::uint32_t w = std::max<std::uint32_t>(1u, t.width), h = std::max<std::uint32_t>(1u, t.height);
    const int mips = std::max<int>(1, t.mipCount);
    for (int m = 0; m < mips; ++m) {
        const std::uint64_t bw = (w + 3u) / 4u, bh = (h + 3u) / 4u;
        switch (t.format) {
            case TextureFormat::RGBA8_sRGB:
            case TextureFormat::RGBA8: total += static_cast<std::uint64_t>(w) * h * 4u; break;
            case TextureFormat::BC7_sRGB:
            case TextureFormat::BC7:
            case TextureFormat::BC5: total += bw * bh * 16u; break;
            case TextureFormat::BC4: total += bw * bh * 8u; break;
        }
        w = std::max<std::uint32_t>(1u, w / 2u);
        h = std::max<std::uint32_t>(1u, h / 2u);
    }
    return total;
}

const TextureDesc* CharacterMaterials::find(MaterialSlot s) const {
    for (const TextureDesc& t : textures)
        if (t.slot == s) return &t;
    return nullptr;
}

// --- CharacterAsset ---------------------------------------------------------------------

int CharacterAsset::findMorph(const std::string& n) const {
    for (std::size_t i = 0; i < morphTargets.size(); ++i)
        if (morphTargets[i].name == n) return static_cast<int>(i);
    return -1;
}

int CharacterAsset::findClip(const std::string& n) const {
    for (std::size_t i = 0; i < clips.size(); ++i)
        if (clips[i].clip.name == n) return static_cast<int>(i);
    return -1;
}

int CharacterAsset::selectLod(float distance) const {
    for (std::size_t i = 0; i < lods.size(); ++i)
        if (distance <= lods[i].maxDistance) return static_cast<int>(i);
    return lods.empty() ? -1 : static_cast<int>(lods.size()) - 1;
}

} // namespace fuhglgraphics::character
