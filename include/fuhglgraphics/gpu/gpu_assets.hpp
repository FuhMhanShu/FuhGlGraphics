#pragma once

/// @file gpu_assets.hpp
/// @brief B4b GPU asset pipeline stage: derived asset -> GPU asset.
///
/// Pipeline (B4a database + this module):
///
///   source file -> importer -> derived bytes (content-hash keyed, on disk)
///                            -> GpuAssets: GL mesh/texture objects, deduplicated by
///                               derived key, lifetime-tracked in the GpuResourceRegistry,
///                               async loaded (loadAsync) + created on the GL thread.
///
/// Derived formats (little-endian, versioned by magic):
///   mesh pack "FGGM": u32 magic, u32 version, u32 primitiveCount, then per primitive a
///                     packed MeshData ("FGMD": u32 vertexCount, u32 indexCount,
///                     vertexCount * 11 floats, indexCount * u32).
///   texture   "FGGT": u32 magic, u32 version, u32 width, u32 height, w*h RGBA8 pixels.
///
/// The glTF importer (B4a, version 2) emits the mesh-pack format for .gltf/.glb; raw
/// RGBA8 textures use the "FGGT" layout directly (source == derived format). Reloading:
/// after importChanged() call reloadIfChanged(id) — assets whose derived key changed are
/// recreated, identical ones keep their GL objects (dedup by key, not by id).

#include "../anim/animation.hpp"
#include "../assets/asset_database.hpp"
#include "../assets/gltf_pack.hpp"
#include "../assets/mesh_pack.hpp"
#include "gpu_resources.hpp"

#include <fuhgl/gl/texture.hpp>
#include <fuhgl/render/material.hpp>
#include <fuhgl/render/mesh.hpp>

#include <chrono>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::gpu {

// --- GPU assets --------------------------------------------------------------------------

/// @brief The GL meshes of one asset (one per derived primitive, in order). Assets with
/// identical derived data (same key) share their Mesh objects (shared_ptr).
struct GpuMeshAsset {
    std::vector<std::shared_ptr<fuhgl::render::Mesh>> primitives;
    std::uint64_t derivedKey = 0; ///< derived key the objects were created from
};

/// @brief The GL texture of one asset (RGBA8, linear filtered, no mipmaps). The registry
/// record (`tracked`) lives and dies with this object, like the texture itself.
struct GpuTextureAsset {
    std::unique_ptr<fuhgl::Texture> texture;
    TrackedResource tracked;      ///< A4 registry record (follows the texture's lifetime)
    int width = 0, height = 0;
    std::uint64_t derivedKey = 0;
};

/// @brief B4e: the materials of one glTF asset as GPU objects. The textures are the decoded
/// images the materials use (derived "FGGX" trailer — GLB-embedded ones included); every
/// Material is a preset material (builtinShader) pointing into `textures`. Assets with the
/// same derived key share one object (shared_ptr), like meshes.
struct GpuMaterialAsset {
    std::vector<std::unique_ptr<fuhgl::Texture>> textures; ///< one per packed image (mipmapped, repeat)
    std::vector<TrackedResource> tracked;                  ///< A4 registry records (same lifetime)
    std::vector<fuhgl::render::Material> materials;        ///< one preset Material per glTF material
    std::vector<int> primitiveMaterials;                   ///< per mesh-pack primitive, -1 = default
    std::uint64_t derivedKey = 0;
    std::size_t textureBytes = 0;
    /// @brief The material of mesh-pack primitive `i`; nullptr = use the default material.
    const fuhgl::render::Material* materialOfPrimitive(std::size_t i) const {
        if (i >= primitiveMaterials.size()) return nullptr;
        const int m = primitiveMaterials[i];
        return m >= 0 && m < static_cast<int>(materials.size()) ? &materials[static_cast<std::size_t>(m)] : nullptr;
    }
};

/// @brief B4e: the animation clips of one glTF asset (CPU data: node-name keyed TRS channels
/// — what anim::AnimationPlayer plays). Dedup by derived key, like the GPU objects.
struct GpuAnimationAsset {
    std::vector<anim::AnimationClip> clips;
    std::uint64_t derivedKey = 0;
};

/// @brief Cache of GL assets over the AssetDatabase's derived data: request by id, dedup
/// by derived key, async load + GL-thread creation via update(), release/clear, reload
/// after re-import. All GL calls happen on the calling (GL) thread; the file reads run
/// on the database's worker threads.
class GpuAssets {
public:
    GpuAssets();
    ~GpuAssets();
    GpuAssets(const GpuAssets&) = delete;
    GpuAssets& operator=(const GpuAssets&) = delete;

    /// @brief The database GPU objects are created from (all requests go through it).
    void setDatabase(const assets::AssetDatabase* db) { db_ = db; }
    /// @brief Registry the created objects are tracked in (default: shared registry).
    void setRegistry(GpuResourceRegistry* registry) { registry_ = registry; }

    /// @brief Requests the GL mesh set for the asset. Returns it when resident; when not,
    /// an async load is started and nullptr is returned — call update() until it completes.
    /// Assets sharing a derived key share their GL objects (one load, one upload).
    const GpuMeshAsset* requestMeshes(const assets::AssetId& id);
    /// @brief Same protocol for textures (derived "FGGT" RGBA8).
    const GpuTextureAsset* requestTexture(const assets::AssetId& id);

    /// @brief B4e: materials + textures of a glTF asset (derived "FGGX" trailer). Same
    /// protocol as requestMeshes: nullptr until update() completed the async load. An asset
    /// without materials/images yields an asset with empty vectors.
    const GpuMaterialAsset* requestMaterials(const assets::AssetId& id);
    /// @brief B4e: animation clips of a glTF asset (no GL objects; same async protocol).
    const GpuAnimationAsset* requestAnimations(const assets::AssetId& id);

    /// @brief GL thread: completes finished loads (unpack + create the GL objects).
    /// @return the number of GPU assets created in this call.
    int update();

    /// @brief Releases the GPU objects of one asset (immediately; pending loads are dropped
    /// when they complete — their objects are then not created). false when unknown.
    bool release(const assets::AssetId& id);
    /// @brief Releases everything.
    void clear();

    /// @brief After importChanged(): recreates the GPU objects when the asset's derived key
    /// changed (source or dependencies edited); keeps them when the key is the same.
    /// @return true when the objects are resident and up to date afterwards.
    bool reloadIfChanged(const assets::AssetId& id);

    const GpuMeshAsset* findMeshes(const assets::AssetId& id) const;
    const GpuTextureAsset* findTexture(const assets::AssetId& id) const;
    const GpuMaterialAsset* findMaterials(const assets::AssetId& id) const;
    const GpuAnimationAsset* findAnimations(const assets::AssetId& id) const;

    struct Stats {
        std::uint32_t created = 0;  ///< GPU assets created (cumulative)
        std::uint32_t deduped = 0;  ///< requests served from an existing derived-key twin
        std::uint32_t pending = 0;  ///< loads in flight right now
        std::uint32_t evicted = 0;  ///< GPU assets released (release/clear/reload)
        std::uint32_t failed = 0;   ///< loads whose derived data was unreadable/corrupt
        std::size_t meshBytes = 0;  ///< vertex + index bytes currently resident
        std::size_t textureBytes = 0;  ///< standalone textures + material textures
    };
    Stats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    const assets::AssetDatabase* db_ = nullptr;
    GpuResourceRegistry* registry_ = &GpuResourceRegistry::shared();
};

} // namespace fuhglgraphics::gpu
