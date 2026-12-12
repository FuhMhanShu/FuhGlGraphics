#pragma once

/// @file streaming.hpp
/// @brief G42 world streaming: keeps big generated worlds (procedural::generateWorld) fluid.
///
/// The world is split into chunksPerSide x chunksPerSide square chunks. Per chunk a worker
/// thread builds (pure CPU, no GL):
///  - the terrain patch as an LOD chain (grid subsampled 1, 2, 4, ... from the FULL
///    heightmap: normals/colors identical across chunk borders) with skirts that hide the
///    T-junction cracks between neighbours on different LOD levels;
///  - all placed objects of the chunk, batched per kind into ONE world-space mesh
///    (static batching: trees, bushes, rocks, clutter, road props, road + bridge ribbons)
///    and turned into an LOD chain with FuhGLCore F47 buildLodChain(); the coarsest object
///    level is optionally faceted low poly (flatShaded);
///  - buildings stay individual (own facade/roof textures) but get LOD chains too.
/// WorldStreamer::update(camera) then — on the GL thread — unloads chunks outside
/// unloadRadius (hysteresis), requests missing chunks inside loadRadius nearest-first, uploads
/// at most uploadsPerFrame finished chunks into the scene (MeshComponent::addLodMesh) and
/// hides small kinds (clutter, bushes) beyond their draw distance.
///
/// The GeneratedWorld must outlive the streamer and must not change while it runs
/// (workers read it concurrently). Cities (PlacedCity, city-local meshes) are not streamed.

#include "../procedural/worldgen.hpp"
#include "../scene/component.hpp"
#include "../scene/node.hpp"
#include "../gpu/gpu_resources.hpp"
#include "../render/instance_batch.hpp"

#include <fuhgl/math.hpp>
#include <fuhgl/render/lod.hpp>
#include <fuhgl/render/mesh.hpp>

#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace fuhglgraphics::world {

class WorldSimulation;

/// @brief Kind of a streamed mesh (one batched mesh per kind and chunk, buildings per house).
enum class ChunkMeshKind {
    Terrain = 0,
    Trees,
    Bushes,
    Rocks,
    Clutter,
    RoadProps,
    Roads,
    Bridges,
    BuildingWalls,
    BuildingRoof,
    BuildingDetail,
    BuildingGlass,
    CityGround,     ///< C4: city base plate (textured app-side)
    CityRoads,      ///< C4: street slabs incl. gate aprons
    CityPavements,  ///< C4: sidewalks, lots, park lawns
    CityDistricts,  ///< C4: voronoi district plates
    CityWalls,      ///< C4: era city wall + towers (vertex colors)
};
constexpr int kChunkMeshKindCount = 17;
const char* chunkMeshKindName(ChunkMeshKind k);

/// @brief Integer chunk coordinate (0..chunksPerSide-1 on both axes).
struct ChunkCoord {
    int x = 0, z = 0;
    bool operator==(const ChunkCoord& o) const { return x == o.x && z == o.z; }
    bool operator!=(const ChunkCoord& o) const { return !(*this == o); }
    bool operator<(const ChunkCoord& o) const { return z != o.z ? z < o.z : x < o.x; }
};

/// @brief Streaming / LOD configuration.
struct StreamParams {
    int chunksPerSide = 8;          ///< world split into N x N chunks
    float loadRadius = 160.f;       ///< chunks whose XZ rectangle is closer than this are loaded
    float unloadRadius = 200.f;     ///< loaded chunks farther than this are dropped (>= loadRadius)
    int workerThreads = 2;          ///< CPU build threads (0 = build synchronously inside update())
    int uploadsPerFrame = 2;        ///< max chunks uploaded to the GPU per update() (frame-time budget)

    int terrainLods = 4;            ///< terrain grid levels per chunk (step 1, 2, 4, ...)
    float skirtDepth = 0.f;         ///< skirt height below the edge (0 = auto: 2% heightScale + cell size)
    /// Terrain LOD switch distances as multiples of the chunk size (level i+1 from
    /// terrainLodSteps[i] * chunkSize). Missing entries continue the last factor * 2.
    std::vector<float> terrainLodSteps{1.0f, 2.0f, 3.5f};

    int objectLods = 3;             ///< LOD levels for batched objects and buildings
    float objectLodRatio = 0.35f;   ///< triangle ratio per object LOD level
    std::vector<float> objectLodSteps{0.75f, 1.75f}; ///< like terrainLodSteps, for objects
    bool lowPolyFarObjects = true;  ///< coarsest object level faceted (flatShaded, face colors)

    /// Max draw distance per kind as a multiple of loadRadius (<= 0 = always drawn when loaded).
    std::array<float, kChunkMeshKindCount> drawDistance{
        0.f,   // Terrain
        0.f,   // Trees
        0.6f,  // Bushes
        0.75f, // Rocks
        0.3f,  // Clutter
        0.45f, // RoadProps
        0.f,   // Roads
        0.f,   // Bridges
        0.f, 0.f, 0.5f, 0.6f, // BuildingWalls, BuildingRoof, BuildingDetail, BuildingGlass
        0.f, 0.f, 0.6f, 0.6f, 0.6f}; // CityGround, CityRoads, CityPavements, CityDistricts, CityWalls
    bool includeBuildingInteriors = false; ///< PlacedMesh::interiorMesh/doorMesh are skipped by default
    /// C3: GL-thread time budget for uploads per update() in ms. 0 = upload whole chunks
    /// (uploadsPerFrame). > 0: chunks are uploaded mesh by mesh across frames (at least one
    /// mesh per update) and attached to the scene only when complete (no partial pop-in).
    float uploadBudgetMs = 0.f;
    /// F51: with uploadBudgetMs > 0, copy at most this many bytes of one buffer per upload step
    /// (glBufferSubData slices, FuhGLCore Mesh::beginMeshData/continueMeshData) instead of one
    /// whole LOD level — a 7 MiB terrain level no longer blows the frame budget in one call.
    /// 0 = whole levels (default). The bounding spheres are always precomputed on the workers.
    std::size_t uploadSliceBytes = 0;
    /// 12e: with a bound simulation (WorldStreamer::setSimulation) and instancedVegetation, the
    /// streamed vegetation batches are re-filtered through WorldSimulation::survives() whenever
    /// the simulation advanced by this many fixed steps (burnt areas thin out live; regrowth
    /// brings instances back). 0 = off (all placed instances are drawn, as before).
    int simVegetationInterval = 0;
    /// C3: CPU region cache in bytes (0 = off). The CPU data of resident chunks is kept and
    /// moved into an LRU cache on unload; re-entering a cached chunk skips the rebuild.
    std::size_t cacheBytes = 0;
    /// C3c: trees/bushes that use shared prototypes (WorldGenParams::vegetationVariants) are not
    /// baked into the chunk meshes but drawn as instances: one culled LOD render::InstanceBatch
    /// per prototype over all resident chunks (WorldStreamer::instanceBatches()).
    bool instancedVegetation = false;
    /// C5b: pooled city houses (WorldGenParams::cityHouseVariants) are drawn as instances too:
    /// per house prototype and mesh part (walls / roof / details / glass, + interior and doors with
    /// includeBuildingInteriors) one culled LOD render::InstanceBatch over all resident chunks.
    /// Houses without a prototype stay baked. Per-house tint is not applied to instances.
    /// Batch materials come from BatchSetup (kind + house key, see houseProtoKey()).
    bool instancedHouses = false;
    /// Static batching for buildings (towns, geo imports): per chunk ONE mesh per building part
    /// and material — walls per FacadeMaterial, roofs per RoofMaterial, all details, all glass —
    /// instead of up to four meshes per house (a town of 5000 houses: ~20000 draw calls -> a few
    /// per chunk). Per-house tint is baked into the vertex colors. EntrySetup then receives as
    /// `building` the index of one house of the batch (same facade / roof material as all of
    /// them), so material code written for individual houses keeps working. Houses drawn as
    /// prototype instances (instancedHouses) are not affected.
    bool batchBuildings = false;
    /// C4: stream the cities (PlacedCity) chunk by chunk: the city's static slabs are cut
    /// per chunk (triangle centroid), its buildings/bushes/landmarks placed by position.
    /// Off by default: cities attach as before (city-local meshes at once).
    bool streamCities = false;
};

/// @brief C5b: batch keys >= kHouseProtoKeyBase address one mesh part of one house prototype
/// (below: GeneratedWorld::vegetationPrototypes indices).
constexpr int kHouseProtoKeyBase = 1 << 24;
/// @brief House part indices: 0 walls, 1 roof, 2 details, 3 glass, 4 interior, 5 doors.
constexpr int kHousePartCount = 6;
inline int houseProtoKey(int housePrototype, int part) { return kHouseProtoKeyBase + housePrototype * 8 + part; }
inline bool isHouseProtoKey(int key) { return key >= kHouseProtoKeyBase; }
inline int housePrototypeOfKey(int key) { return (key - kHouseProtoKeyBase) / 8; }
inline int housePartOfKey(int key) { return (key - kHouseProtoKeyBase) % 8; }

/// @brief C3c: instances of one vegetation prototype inside a chunk (world transforms).
struct ChunkInstances {
    int prototype = -1; ///< index into GeneratedWorld::vegetationPrototypes, or a houseProtoKey() (C5b)
    ChunkMeshKind kind = ChunkMeshKind::Trees;
    std::vector<fuhgl::math::Mat4> world;
    /// 12e: stable placement id per instance (vegetation only; parallel to `world`, empty for
    /// house parts): trees = index in GeneratedWorld::trees, bushes = kBushIdBase + index in
    /// GeneratedWorld::bushes — the id WorldSimulation::survives() is seeded with.
    std::vector<std::uint32_t> ids;
};
constexpr std::uint32_t kBushIdBase = 1u << 24;

/// @brief One streamed mesh of a chunk (CPU side): the LOD chain + switch distances.
struct ChunkMeshData {
    ChunkMeshKind kind = ChunkMeshKind::Terrain;
    int building = -1;                          ///< building kinds: index into GeneratedWorld::buildings
    int city = -1;                              ///< C4 city kinds: index into GeneratedWorld::cities
    int cityBuilding = -1;                      ///< C4: index into PlacedCity::buildings/bushes/landmarks
    std::vector<fuhgl::render::MeshData> lods;  ///< level 0 = full detail (world space)
    std::vector<float> distances;               ///< lods.size()-1 ascending switch distances
    /// F51: bounding sphere (xyz center, w radius) per LOD level, computed on the worker so the
    /// GL thread skips the vertex scan (filled by buildChunk / the prototype worker).
    std::vector<fuhgl::math::Vec4> spheres;
};

/// @brief C4: the city parts of one chunk, pre-cut once at streamer setup (read-only for
/// the workers): the city's static slabs (ground/roads/pavements/districts/walls) cut to
/// the chunk rectangle by triangle centroid, and its buildings/bushes/landmarks (world
/// position = city origin + city-local position).
struct CityChunkParts {
    struct Flat {
        ChunkMeshKind kind = ChunkMeshKind::CityGround;
        fuhgl::render::MeshData world; ///< city-local slab transformed to world space
    };
    struct Placed {
        int city = -1;                  ///< index into GeneratedWorld::cities
        int index = -1;                 ///< index into the PlacedCity list the pm lives in
        const procedural::PlacedMesh* pm = nullptr;
    };
    std::vector<Flat> flats;
    std::vector<Placed> buildings;
    std::vector<Placed> bushes;
    std::vector<Placed> landmarks;
};

/// @brief C4: cuts all cities into chunk parts (call once per streamer; the result is
/// read-only afterwards, buildChunk()/update() read it from any thread). Chunks without
/// city content have no entry.
std::map<ChunkCoord, CityChunkParts> prepareCityChunks(const procedural::GeneratedWorld& world,
                                                      const StreamParams& params);

/// @brief Everything one chunk needs — built on a worker, uploaded on the GL thread.
struct ChunkData {
    ChunkCoord coord;
    fuhgl::math::Vec3 boundsMin{0.f, 0.f, 0.f}; ///< world AABB of the terrain patch (+ objects)
    fuhgl::math::Vec3 boundsMax{0.f, 0.f, 0.f};
    std::vector<ChunkMeshData> meshes;
    std::vector<ChunkInstances> instances;      ///< C3c: instanced vegetation (instancedVegetation)
    float buildMs = 0.f;                        ///< C3: worker time spent in buildChunk()
    std::size_t triangleCount(int lod) const;   ///< sum over meshes at LOD level lod (clamped)
    std::size_t byteSize() const;               ///< C3: vertex + index bytes over all LOD levels
};

/// @brief C3 streaming statistics (cumulative unless noted).
struct StreamStats {
    std::uint32_t chunksBuilt = 0;    ///< finished worker builds taken by the streamer
    std::uint32_t chunksUploaded = 0; ///< chunks made resident
    std::uint32_t cacheHits = 0;      ///< chunks restored from the region cache (no rebuild)
    std::uint32_t cacheEvictions = 0;
    double buildMsTotal = 0.0;        ///< worker time of the taken builds
    double lastUploadMs = 0.0;        ///< GL-thread upload time of the last update()
    double maxUploadMs = 0.0;         ///< worst update() upload time so far
    std::size_t cacheBytes = 0;       ///< CPU bytes currently in the region cache
    std::size_t residentGpuBytes = 0; ///< vertex + index bytes of the resident chunks
    std::uint32_t vegetationRefilters = 0; ///< 12e: simulation-driven re-filters of the vegetation batches
    std::uint32_t charredInstances = 0;    ///< 12e: placements drawn charred (burnt down) instead of vanishing, after the last re-filter
};

// ---- pure CPU building blocks (no GL, thread safe on a const world) -----------------

/// @brief Heightmap sample range [x0, x1] x [z0, z1] (inclusive) of a chunk; neighbours
/// share their border samples.
void chunkSampleRange(const procedural::GeneratedWorld& w, int chunksPerSide, ChunkCoord c,
                      int& x0, int& z0, int& x1, int& z1);

/// @brief World XZ rectangle of a chunk.
void chunkRect(const procedural::GeneratedWorld& w, int chunksPerSide, ChunkCoord c,
               fuhgl::math::Vec2& mn, fuhgl::math::Vec2& mx);

/// @brief Chunk containing world XZ (clamped to the grid).
ChunkCoord chunkAt(const procedural::GeneratedWorld& w, int chunksPerSide, float x, float z);

/// @brief Terrain patch of a chunk in world space, sampling every `step`-th heightmap cell
/// (the chunk's last row/column is always included, so borders match at every step).
/// Normals/colors come from the full-resolution heightmap (same formula as FuhGLCore
/// heightmapTerrainData) — no lighting seams between chunks. skirtDepth > 0 appends a
/// vertical skirt (both windings) along the 4 edges.
fuhgl::render::MeshData chunkTerrainData(const procedural::GeneratedWorld& w, int chunksPerSide,
                                         ChunkCoord c, int step, float skirtDepth,
                                         float uvScale = 0.1f);

/// @brief Appends `src` transformed by position/rotY/scale with vertex colors * tint
/// (world-space static batching).
void appendTransformed(fuhgl::render::MeshData& dst, const fuhgl::render::MeshData& src,
                       const fuhgl::math::Vec3& position, float rotY, float scale,
                       const fuhgl::math::Vec3& tint = {1.f, 1.f, 1.f});

/// @brief Builds the complete ChunkData (terrain LODs + batched object LODs + buildings).
ChunkData buildChunk(const procedural::GeneratedWorld& w, const StreamParams& p, ChunkCoord c,
                     const std::map<ChunkCoord, CityChunkParts>* cityParts = nullptr);

/// @brief Chunks within `radius` of camera XZ (distance to the chunk rectangle), nearest first.
std::vector<ChunkCoord> chunksInRadius(const procedural::GeneratedWorld& w, int chunksPerSide,
                                       const fuhgl::math::Vec3& camPos, float radius);

/// @brief XZ distance from a point to a chunk rectangle (0 inside).
float chunkDistance(const procedural::GeneratedWorld& w, int chunksPerSide, ChunkCoord c,
                    const fuhgl::math::Vec3& camPos);

// ---- threaded CPU scheduler ----------------------------------------------------------

/// @brief Builds requested chunks on worker threads (or synchronously with 0 threads).
/// Requests are processed nearest-to-the-last-focus first; results are collected with
/// takeFinished(). No GL — usable/testable without a context.
class ChunkScheduler {
public:
    ChunkScheduler(const procedural::GeneratedWorld& world, StreamParams params,
                   std::shared_ptr<const std::map<ChunkCoord, CityChunkParts>> cityParts = nullptr);
    ~ChunkScheduler(); ///< stops and joins the workers (pending jobs are dropped)

    ChunkScheduler(const ChunkScheduler&) = delete;
    ChunkScheduler& operator=(const ChunkScheduler&) = delete;

    /// @brief Queues a chunk (no-op when already queued, building or finished).
    void request(ChunkCoord c);
    /// @brief Drops a queued or finished chunk (a chunk being built is discarded when done).
    void cancel(ChunkCoord c);
    /// @brief Sets the point the queue is ordered by (nearest first).
    void setFocus(const fuhgl::math::Vec3& camPos);
    /// @brief True while the chunk is queued, being built or finished-but-not-taken.
    bool inFlight(ChunkCoord c) const;
    /// @brief Takes up to `max` finished chunks, nearest to the focus first. With 0 worker
    /// threads, builds up to `max` queued chunks synchronously first.
    std::vector<ChunkData> takeFinished(std::size_t max);
    /// @brief Blocks until no chunk is queued or being built (tests / loading screens).
    void waitIdle();

    std::size_t queuedCount() const;
    std::size_t finishedCount() const;
    const StreamParams& params() const { return params_; }

private:
    void workerLoop();
    bool popNearestLocked(ChunkCoord& out);

    const procedural::GeneratedWorld& world_;
    StreamParams params_;
    std::shared_ptr<const std::map<ChunkCoord, CityChunkParts>> cityParts_; ///< C4, read-only
    mutable std::mutex mutex_;
    std::condition_variable cv_, idleCv_;
    std::vector<ChunkCoord> queue_;
    std::set<ChunkCoord> building_, cancelled_;
    std::map<ChunkCoord, ChunkData> finished_;
    fuhgl::math::Vec3 focus_{0.f, 0.f, 0.f};
    bool stop_ = false;
    std::vector<std::thread> workers_;
};

// ---- GL side: scene integration ------------------------------------------------------

/// @brief Streams a GeneratedWorld into a scene node (see file comment). update() must be
/// called on the GL thread with a current context (uploads + frees GL meshes).
class WorldStreamer {
public:
    /// @brief Called for every uploaded MeshEntry — set materials/textures here (terrain splat
    /// textures, facade per building, glass material, city slabs, ...). building = -1 for
    /// batched kinds; city/cityBuilding = -1 outside streamed cities (C4).
    using EntrySetup = std::function<void(scene::MeshEntry& entry, ChunkMeshKind kind, int building,
                                          int city, int cityBuilding)>;

    WorldStreamer(const procedural::GeneratedWorld& world, scene::Node& parent,
                  StreamParams params = {});
    ~WorldStreamer(); ///< removes all chunk nodes (needs the GL context for freeing meshes)

    WorldStreamer(const WorldStreamer&) = delete;
    WorldStreamer& operator=(const WorldStreamer&) = delete;

    void setEntrySetup(EntrySetup fn) { setup_ = std::move(fn); }

    /// @brief One streaming step for the camera position (call once per frame).
    void update(const fuhgl::math::Vec3& camPos);
    /// @brief Loads everything inside loadRadius around camPos before returning (loading screen).
    void preload(const fuhgl::math::Vec3& camPos);

    bool isResident(ChunkCoord c) const { return resident_.count(c) != 0; }
    std::size_t residentCount() const { return resident_.size(); }
    std::size_t pendingCount() const {
        return scheduler_->queuedCount() + scheduler_->finishedCount() + staging_.size();
    }
    /// @brief Uploaded meshes (LodMesh) over all resident chunks.
    std::size_t residentMeshCount() const;
    /// @brief Resident chunks attached with fewer meshes than their data holds (must stay 0:
    /// a chunk is only attached once every mesh / LOD level is uploaded).
    std::size_t incompleteResidentCount() const;
    /// @brief Chunks uploaded / unloaded by the last update().
    int lastUploads() const { return lastUploads_; }
    int lastUnloads() const { return lastUnloads_; }
    /// @brief C3: build/upload/cache statistics.
    const StreamStats& stats() const { return stats_; }
    /// @brief C3c: one culled LOD instance batch per vegetation prototype with resident instances
    /// (pass to DeferredRenderer::setInstanceBatches, merged with FrameData::instanceBatches).
    const std::vector<render::InstanceBatch*>& instanceBatches() const { return batchList_; }
    /// @brief C3c: called once per prototype batch when it is created (material, materialId, ...).
    using BatchSetup = std::function<void(render::InstanceBatch& batch, ChunkMeshKind kind, int prototype)>;
    void setBatchSetup(BatchSetup fn) { batchSetup_ = std::move(fn); }
    /// @brief 12e: couples the coupled world simulation to the streamed world (not owned; must
    /// outlive the streamer or be reset with nullptr). Effects: the terrain chunk entries opt
    /// into the live field atlas (`MeshEntry::simTint`; the app binds it with
    /// DeferredRenderer::setSimFields) and, with StreamParams::simVegetationInterval > 0, the
    /// instanced vegetation follows WorldSimulation::survives(). Resident terrain picks the tint
    /// up on the next load; call before the first update() for a consistent start.
    void setSimulation(const WorldSimulation* sim) { sim_ = sim; simEpoch_ = ~std::uint64_t(0); }
    /// @brief C3: GPU registry the resident chunk meshes are reported to (default: shared).
    void setGpuRegistry(gpu::GpuResourceRegistry* registry);
    const StreamParams& params() const { return scheduler_->params(); }

private:
    struct KindGroup {
        scene::Node* node = nullptr;
        scene::MeshComponent* mc = nullptr;
        std::vector<scene::MeshEntry> hidden; ///< entries parked here while beyond draw distance
        bool visible = true;
    };
    struct Resident {
        scene::Node* node = nullptr;
        ChunkData cpu;                 ///< C3: CPU data kept for the region cache (cacheBytes > 0)
        std::vector<ChunkInstances> instances; ///< C3c: vegetation instances of this chunk
        gpu::TrackedResource tracked;  ///< C3: geometry bytes in the GPU registry
        std::size_t gpuBytes = 0;
        std::deque<fuhgl::render::LodMesh> lods; ///< deque: stable addresses for MeshEntry::lod
        std::array<KindGroup, kChunkMeshKindCount> groups{};
        std::size_t meshCount = 0;
        std::size_t expectedMeshes = 0; ///< meshes of the chunk data (complete when meshCount == this)
    };
    void upload(ChunkData&& data);
    /// C3: incremental upload — GL meshes of a chunk built piece by piece, attached when complete
    struct Staging {
        ChunkData data;
        std::size_t next = 0;                                  ///< next ChunkMeshData to upload
        bool levelFailed = false;
        std::optional<fuhgl::render::Mesh> cur;                ///< F51: level being uploaded in slices
        std::vector<std::vector<fuhgl::render::Mesh>> meshes;  ///< uploaded levels per ChunkMeshData
    };
    void attach(ChunkData&& data, std::vector<std::vector<fuhgl::render::Mesh>>&& meshes);
    bool uploadPiece(Staging& st); ///< uploads one LOD level; false when the chunk is complete
    void cachePut(ChunkData&& data);
    bool cacheTake(ChunkCoord c, ChunkData& out);
    void unload(ChunkCoord c);
    void updateVisibility(const fuhgl::math::Vec3& camPos);

    const procedural::GeneratedWorld& world_;
    scene::Node& parent_;
    std::unique_ptr<ChunkScheduler> scheduler_; ///< C4: created after the city parts are cut
    EntrySetup setup_;
    std::map<ChunkCoord, Resident> resident_;
    std::set<ChunkCoord> requested_;
    int lastUploads_ = 0, lastUnloads_ = 0;
    std::deque<Staging> staging_;                 ///< C3: chunks being uploaded (budgeted)
    std::map<ChunkCoord, ChunkData> cache_;       ///< C3: region cache
    std::deque<ChunkCoord> cacheOrder_;           ///< LRU order (front = oldest)
    StreamStats stats_;
    gpu::GpuResourceRegistry* registry_ = nullptr;
    // C3c instanced vegetation: per prototype a shared LOD chain + one batch
    struct Proto {
        ChunkMeshKind kind = ChunkMeshKind::Trees;
        fuhgl::render::LodMesh lod;
        std::unique_ptr<render::InstanceBatch> batch;
        std::unique_ptr<render::InstanceBatch> charBatch; ///< burnt-down placements: same LOD chain, charred material
        int maxInstances = 0;
        bool dirty = false;
        bool requested = false; ///< LOD chain queued on the prototype worker
    };
    void syncInstanceBatches();
    void protoWorkerLoop();
    // prototype LOD chains are simplified off the GL thread (first use would stall it ~200 ms)
    std::thread protoWorker_;
    std::mutex protoMutex_;
    std::condition_variable protoCv_;
    std::deque<int> protoQueue_;
    std::map<int, ChunkMeshData> protoReady_;
    bool protoStop_ = false;
    std::map<int, Proto> protos_;
    std::vector<render::InstanceBatch*> batchList_;
    std::map<int, int> protoPlacements_;    ///< placements per batch key (vegetation prototype / house part) in the whole world
    fuhgl::render::Material vegMaterial_;   ///< default preset for vegetation batches
    fuhgl::render::Material charMaterial_;  ///< 12e: charred remains of burnt trees / bushes
    BatchSetup batchSetup_;
    const WorldSimulation* sim_ = nullptr;  ///< 12e (setSimulation)
    std::uint64_t simEpoch_ = ~std::uint64_t(0); ///< stepCount()/interval of the last vegetation filter
};

} // namespace fuhglgraphics::world
