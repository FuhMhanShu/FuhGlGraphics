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

#include "../assets/asset_database.hpp"
#include "../assets/mesh_pack.hpp"
#include "gpu_resources.hpp"

#include <fuhgl/gl/texture.hpp>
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

    struct Stats {
        std::uint32_t created = 0;  ///< GPU assets created (cumulative)
        std::uint32_t deduped = 0;  ///< requests served from an existing derived-key twin
        std::uint32_t pending = 0;  ///< loads in flight right now
        std::uint32_t evicted = 0;  ///< GPU assets released (release/clear/reload)
        std::uint32_t failed = 0;   ///< loads whose derived data was unreadable/corrupt
        std::size_t meshBytes = 0;  ///< vertex + index bytes currently resident
        std::size_t textureBytes = 0;
    };
    Stats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    const assets::AssetDatabase* db_ = nullptr;
    GpuResourceRegistry* registry_ = &GpuResourceRegistry::shared();
};

} // namespace fuhglgraphics::gpu
