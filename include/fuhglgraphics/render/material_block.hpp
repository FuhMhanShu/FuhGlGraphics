#pragma once

/// @file material_block.hpp
/// @brief Unified GPU material parameters (Milestone B2): one std140 `MaterialBlock` per
/// material — base color, emission, metallic / roughness / AO, normal + height (parallax)
/// map flags, transmission / IOR and four custom parameters — uploaded for all materials of a
/// frame in ONE uniform-buffer update and selected per draw with one glBindBufferRange
/// (instead of ~12 glUniform calls per draw item).
///
/// - `materialBlockFrom()` maps a FuhGLCore preset material (`builtinShader = true`) to a
///   block; any other material (custom program) gets the neutral default.
/// - `MaterialInstance`: a base material + per-instance overrides (color, emission, PBR,
///   transmission/IOR, custom) without copying textures/programs — resolved with
///   `MaterialInstance::block()`.
/// - `MaterialBlockBuffer`: per-frame CPU staging (deduplicated by material pointer / instance)
///   + the UBO; `slotFor()` during the frame, `upload()` once, `bind(slot)` per draw.
/// - GLSL side: kMaterialBlockGlsl declares the block and aliases the former uniform names
///   (`uAlbedo`, `uMetallic`, … become macros), so shaders keep their code.
///
/// The CPU parts (block packing, staging, instances) are pure and unit-testable.

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace fuhgl::render {
class Material;
} // namespace fuhgl::render

namespace fuhglgraphics::render {

/// @brief std140 layout (6 x vec4 = 96 bytes). Mirrored by kMaterialBlockGlsl.
struct MaterialBlock {
    float baseColor[4] = {1.f, 1.f, 1.f, 1.f};   ///< rgb albedo, a = opacity
    float emissive[4] = {0.f, 0.f, 0.f, 0.f};    ///< rgb emission, a unused
    float pbr[4] = {0.f, 0.5f, 1.f, 0.03f};      ///< metallic, roughness, ao, parallaxScale
    std::int32_t flags[4] = {0, 0, 0, 12};       ///< useAlbedoTex, useNormalMap, useHeightMap, parallaxLayers
    float optics[4] = {0.f, 1.5f, 0.f, 0.f};     ///< transmission, ior, alpha cutoff (0 = off), maps (1 emissive, 2 surface)
    float custom[4] = {0.f, 0.f, 0.f, 0.f};      ///< free per-material parameters
};
static_assert(sizeof(MaterialBlock) == 96, "MaterialBlock must match the std140 GLSL block");

/// @brief Block of a preset material; nullptr or a non-preset material -> neutral default.
MaterialBlock materialBlockFrom(const fuhgl::render::Material* material);
/// @brief Bytewise equality (blocks are plain data).
bool operator==(const MaterialBlock& a, const MaterialBlock& b);
inline bool operator!=(const MaterialBlock& a, const MaterialBlock& b) { return !(a == b); }

/// @brief A material variation: shares the base material's textures/program, overrides
/// selected parameters. Unset overrides fall through to the base.
struct MaterialInstance {
    const fuhgl::render::Material* base = nullptr;
    struct Overrides {
        bool baseColor = false, emissive = false, metallic = false, roughness = false, ao = false,
             transmission = false, ior = false, custom = false;
    } set;
    std::array<float, 4> baseColor{1.f, 1.f, 1.f, 1.f};
    std::array<float, 3> emissive{0.f, 0.f, 0.f};
    float metallic = 0.f, roughness = 0.5f, ao = 1.f, transmission = 0.f, ior = 1.5f;
    std::array<float, 4> custom{0.f, 0.f, 0.f, 0.f};

    MaterialInstance& setBaseColor(float r, float g, float b, float a = 1.f) { baseColor = {r, g, b, a}; set.baseColor = true; return *this; }
    MaterialInstance& setEmissive(float r, float g, float b) { emissive = {r, g, b}; set.emissive = true; return *this; }
    MaterialInstance& setMetallic(float v) { metallic = v; set.metallic = true; return *this; }
    MaterialInstance& setRoughness(float v) { roughness = v; set.roughness = true; return *this; }
    MaterialInstance& setAo(float v) { ao = v; set.ao = true; return *this; }
    MaterialInstance& setTransmission(float v) { transmission = v; set.transmission = true; return *this; }
    MaterialInstance& setIor(float v) { ior = v; set.ior = true; return *this; }
    MaterialInstance& setCustom(float a, float b, float c, float d) { custom = {a, b, c, d}; set.custom = true; return *this; }
    /// @brief base block with the overrides applied.
    MaterialBlock block() const { return blockFor(base); }
    /// @brief Overrides applied on `fallbackBase` when `base` is nullptr (else on `base`).
    MaterialBlock blockFor(const fuhgl::render::Material* fallbackBase) const;
};

/// @brief Per-frame material staging + uniform buffer (binding point kMaterialBlockBinding).
class MaterialBlockBuffer {
public:
    MaterialBlockBuffer();
    ~MaterialBlockBuffer();
    MaterialBlockBuffer(const MaterialBlockBuffer&) = delete;
    MaterialBlockBuffer& operator=(const MaterialBlockBuffer&) = delete;
    MaterialBlockBuffer(MaterialBlockBuffer&&) noexcept;
    MaterialBlockBuffer& operator=(MaterialBlockBuffer&&) noexcept;

    /// @brief Creates the UBO and reads the offset alignment (GL context required). Without
    /// create() the staging still works (unit tests), upload()/bind() are no-ops.
    bool create();
    /// @brief Starts a frame: clears the staging (slot 0 = neutral default block).
    void begin();
    /// @brief Slot of a material this frame (deduplicated by pointer).
    int slotFor(const fuhgl::render::Material* material);
    /// @brief Slot of an instance (deduplicated by instance pointer; textures are still bound
    /// from the item's material by the caller). `fallbackBase` is used when instance->base is
    /// nullptr — then the slot is not deduplicated (the base may differ per item).
    int slotFor(const MaterialInstance* instance, const fuhgl::render::Material* fallbackBase = nullptr);
    /// @brief Slot for an explicit block (no deduplication).
    int slotFor(const MaterialBlock& block);
    /// @brief Uploads all staged blocks in one buffer update (grows the UBO when needed).
    void upload();
    /// @brief Binds slot `slot` to kMaterialBlockBinding (glBindBufferRange).
    void bind(int slot) const;

    int slotCount() const { return static_cast<int>(blocks_.size()); }
    const MaterialBlock& block(int slot) const { return blocks_[static_cast<std::size_t>(slot)]; }
    std::size_t stride() const { return stride_; }
    std::size_t bytesUploadedLastFrame() const { return uploaded_; }
    std::size_t capacityBytes() const { return capacity_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::vector<MaterialBlock> blocks_;
    std::unordered_map<const void*, int> slots_;
    std::size_t stride_ = sizeof(MaterialBlock);
    std::size_t capacity_ = 0;
    std::size_t uploaded_ = 0;
    std::vector<unsigned char> staging_;
};

/// @brief Uniform-buffer binding point of the material block (0 = lights).
constexpr unsigned kMaterialBlockBinding = 2;

/// @brief GLSL declaration of the block + aliases for the classic material uniform names.
/// Insert after `#version` (or `#include "material/block.glsl"` from the shader library).
extern const char* const kMaterialBlockGlsl;

} // namespace fuhglgraphics::render
