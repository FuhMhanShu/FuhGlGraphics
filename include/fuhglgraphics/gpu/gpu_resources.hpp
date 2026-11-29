#pragma once

/// @file gpu_resources.hpp
/// @brief GPU resource registry (Milestone A4): one place that knows every GPU allocation of
/// the engine — debug name, category, kind, lifetime, size/format, estimated bytes — with
/// per-category totals and peaks. Layered on the FuhGLCore RAII wrappers (no rewrite): code
/// keeps owning its fuhgl::Texture / Renderbuffer / Buffer and holds a TrackedResource next
/// to it; the handle registers on creation, labels the GL object (KHR_debug, visible in
/// RenderDoc/Nsight) and unregisters when it is destroyed or reset — so ownership and
/// lifetime of the registration follow the resource itself.
///
/// - Thread-safe (one mutex): streaming/upload threads may register too.
/// - Qt-free; the registry itself makes no GL calls (only the track*() helpers label objects).
/// - GpuResourceRegistry::shared() is the process-wide default every system reports into, so
///   the editor/profiler/MCP get one engine-wide VRAM view; own registries are possible (tests).
/// - Sizes are estimates from format x extent (drivers may pad/compress).

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace fuhgl {
class Texture;
class Renderbuffer;
} // namespace fuhgl

namespace fuhglgraphics::gpu {

enum class ResourceCategory : std::uint8_t {
    GBuffer,    ///< G-buffer + MSAA resolve targets
    PostGraph,  ///< post-processing render graph (pool + dedicated textures)
    Shadow,     ///< shadow maps (single, cascades, cube, moments)
    Reflection, ///< planar reflection targets
    Output,     ///< final output / presentation targets
    Probe,      ///< light probes, IBL
    Particle,   ///< particle buffers
    Skinning,   ///< skinning palettes
    Geometry,   ///< vertex/index/instance buffers
    Texture,    ///< material/asset textures
    Ui,         ///< UI atlases/buffers
    Internal,   ///< small engine-internal resources (dummies, LUTs, UBOs)
    Other,
};
constexpr int kCategoryCount = 13;
const char* categoryName(ResourceCategory c);

enum class ResourceKind : std::uint8_t { Texture, Renderbuffer, Buffer, Aggregate };
const char* kindName(ResourceKind k);

/// @brief Persistent = lives until explicitly released (targets, assets); Transient = frame-
/// or plan-scoped memory that is recycled (render-graph pool).
enum class Lifetime : std::uint8_t { Persistent, Transient };

/// @brief Estimated bytes of a texture: format x extent x layers x samples, + mip chain.
/// `depth` = 3D depth or array layers (6 for a cube), `samples` <= 1 = single-sampled.
std::size_t textureBytes(std::uint32_t internalFormat, int width, int height, int depth = 1, int levels = 1,
                         int samples = 0);

struct ResourceRecord {
    std::uint32_t id = 0;        ///< registry id (0 = invalid)
    std::string name;            ///< debug name, also the GL object label
    ResourceCategory category = ResourceCategory::Other;
    ResourceKind kind = ResourceKind::Texture;
    Lifetime lifetime = Lifetime::Persistent;
    std::uint32_t glName = 0;    ///< GL object name (0 for aggregates)
    int width = 0, height = 0, depth = 1;
    std::uint32_t format = 0;    ///< GL internal format (0 = n/a)
    int samples = 0;
    std::size_t bytes = 0;
    std::uint64_t serial = 0;    ///< creation order
};

struct CategoryStats {
    std::size_t bytes = 0;      ///< live bytes
    std::size_t peakBytes = 0;  ///< highest live bytes seen
    std::uint32_t count = 0;    ///< live resources
};

class GpuResourceRegistry {
public:
    GpuResourceRegistry() = default;
    GpuResourceRegistry(const GpuResourceRegistry&) = delete;
    GpuResourceRegistry& operator=(const GpuResourceRegistry&) = delete;

    /// @brief Process-wide default registry (never destroyed before static teardown).
    static GpuResourceRegistry& shared();

    /// @brief Registers a resource; returns its id (the record's id field is ignored).
    std::uint32_t add(ResourceRecord record);
    /// @brief Changes the byte size (and optionally the GL name) of a live resource.
    void update(std::uint32_t id, std::size_t bytes);
    void remove(std::uint32_t id);

    std::vector<ResourceRecord> snapshot() const; ///< live resources in creation order
    bool find(std::uint32_t id, ResourceRecord& out) const;
    CategoryStats stats(ResourceCategory c) const;
    std::size_t totalBytes() const;
    std::size_t peakBytes() const;
    std::uint32_t liveCount() const;
    std::uint64_t createdCount() const; ///< registrations ever made
    /// @brief Resets the peak values to the current live values (e.g. after a level load).
    void resetPeaks();

private:
    void addBytes(ResourceCategory c, std::size_t bytes);
    void subBytes(ResourceCategory c, std::size_t bytes);
    mutable std::mutex mutex_;
    std::vector<ResourceRecord> live_;
    std::array<CategoryStats, kCategoryCount> stats_{};
    std::size_t total_ = 0, peak_ = 0;
    std::uint32_t nextId_ = 1;
    std::uint64_t serial_ = 0;
};

/// @brief RAII registration handle (move-only). Unregisters on destruction/reset().
class TrackedResource {
public:
    TrackedResource() = default;
    TrackedResource(GpuResourceRegistry& registry, ResourceRecord record)
        : registry_(&registry), id_(registry.add(std::move(record))) {}
    ~TrackedResource() { reset(); }
    TrackedResource(TrackedResource&& o) noexcept : registry_(o.registry_), id_(o.id_) { o.id_ = 0; }
    TrackedResource& operator=(TrackedResource&& o) noexcept {
        if (this != &o) {
            reset();
            registry_ = o.registry_;
            id_ = o.id_;
            o.id_ = 0;
        }
        return *this;
    }
    TrackedResource(const TrackedResource&) = delete;
    TrackedResource& operator=(const TrackedResource&) = delete;

    void reset() {
        if (registry_ && id_) registry_->remove(id_);
        id_ = 0;
    }
    /// @brief Updates the size (no-op when unchanged is the caller's business: cheap anyway).
    void setBytes(std::size_t bytes) { if (registry_ && id_) registry_->update(id_, bytes); }
    std::uint32_t id() const { return id_; }
    explicit operator bool() const { return id_ != 0; }

private:
    GpuResourceRegistry* registry_ = nullptr;
    std::uint32_t id_ = 0;
};

/// @brief Registers an existing texture (storage already allocated) and labels it.
/// `depth` = array layers / 3D depth / 6 for cubes.
TrackedResource trackTexture(GpuResourceRegistry& registry, const fuhgl::Texture& texture, std::string name,
                             ResourceCategory category, std::uint32_t internalFormat, int width, int height,
                             int depth = 1, int levels = 1, int samples = 0,
                             Lifetime lifetime = Lifetime::Persistent);
/// @brief Registers an existing renderbuffer and labels it.
TrackedResource trackRenderbuffer(GpuResourceRegistry& registry, const fuhgl::Renderbuffer& rb, std::string name,
                                  ResourceCategory category, std::uint32_t internalFormat, int width, int height,
                                  int samples = 0);
/// @brief Registers memory owned elsewhere (e.g. inside a FuhGLCore object or a pool) by size.
TrackedResource trackBytes(GpuResourceRegistry& registry, std::string name, ResourceCategory category,
                           std::size_t bytes, ResourceKind kind = ResourceKind::Aggregate,
                           Lifetime lifetime = Lifetime::Persistent, std::uint32_t glName = 0);

/// @brief Text report: totals + per-category table (+ the `top` largest resources).
std::string formatGpuMemory(const GpuResourceRegistry& registry, int top = 10);
/// @brief JSON: {"totalBytes","peakBytes","liveCount","categories":{...},"resources":[...]}.
std::string gpuMemoryToJson(const GpuResourceRegistry& registry);

} // namespace fuhglgraphics::gpu
