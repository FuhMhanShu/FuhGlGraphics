// Unit tests for G42 world streaming (CPU part, no GL): chunk ranges/rects, terrain patches
// (shared borders, consistent normals across LOD steps, skirts), static batching with
// object conservation, LOD chains, radius queries and the threaded ChunkScheduler.

#include "test_framework.hpp"

#include <fuhglgraphics/world/streaming.hpp>

#include <fuhgl/render/simplify.hpp>

#include <cmath>
#include <map>
#include <vector>

using namespace fuhglgraphics;
using world::ChunkCoord;
using world::ChunkMeshKind;
using fuhgl::render::MeshData;

namespace {

constexpr int kF = MeshData::kFloatsPerVertex;

const procedural::GeneratedWorld& smallWorld() {
    static const procedural::GeneratedWorld w = [] {
        procedural::WorldGenParams p;
        p.mode = procedural::WorldGenParams::Mode::Landscape;
        p.seed = 7;
        p.worldSize = 160.f;
        p.terrainGrid = 65;
        p.erosionDroplets = 300;
        p.thermalPasses = 1;
        p.treeCount = 40;
        p.bushCount = 40;
        p.rockCount = 20;
        p.riverCount = 2;
        p.settlementCount = 1;
        p.housesPerSettlement = 3;
        p.clutterCount = 150;
        return procedural::generateWorld(p);
    }();
    return w;
}

std::size_t sumTris(const std::vector<procedural::PlacedMesh>& v) {
    std::size_t n = 0;
    for (const auto& pm : v) n += fuhgl::render::triangleCount(pm.mesh);
    return n;
}

// C4: cities stream through the same chunk pipeline — prepareCityChunks cuts the city slabs
// per chunk (triangle centroid: lossless + disjoint), buildings/bushes/landmarks place by
// position; buildChunk() turns them into City* / Building* meshes; all deterministic.
void testCityStreaming() {
    // a world WITH a city: mode World, cityCount 1, no vegetation (fast, stopAfter settlements)
    procedural::WorldGenParams wp;
    wp.mode = procedural::WorldGenParams::Mode::World;
    wp.seed = 7u;
    wp.worldSize = 200.f;
    wp.terrainGrid = 65;
    wp.erosionDroplets = 200;
    wp.thermalPasses = 1;
    wp.treeCount = 0;
    wp.bushCount = 0;
    wp.rockCount = 0;
    wp.clutterCount = 0;
    wp.settlementCount = 0;
    wp.cityCount = 1;
    wp.stopAfter = procedural::WorldStage::Settlements;
    const procedural::GeneratedWorld w = procedural::generateWorld(wp);
    if (w.cities.empty()) return; // seed with no city: nothing to stream
    world::StreamParams sp;
    sp.chunksPerSide = 8;
    sp.streamCities = true;
    const auto parts = world::prepareCityChunks(w, sp);

    // conservation: every city slab triangle lands in exactly one chunk, buildings too
    std::size_t flats[5] = {};
    const world::ChunkMeshKind slabKinds[5] = {
        world::ChunkMeshKind::CityGround, world::ChunkMeshKind::CityRoads,
        world::ChunkMeshKind::CityPavements, world::ChunkMeshKind::CityDistricts,
        world::ChunkMeshKind::CityWalls};
    const MeshData* citySlabs[5] = {
        &w.cities[0].ground, &w.cities[0].roads, &w.cities[0].pavements,
        &w.cities[0].districts, &w.cities[0].walls};
    std::size_t placedSeen[3] = {};
    std::map<world::ChunkCoord, world::CityChunkParts> again = world::prepareCityChunks(w, sp);
    for (const auto& kv : parts) {
        for (const world::CityChunkParts::Flat& f : kv.second.flats)
            for (int k = 0; k < 5; ++k)
                if (f.kind == slabKinds[k]) flats[k] += fuhgl::render::triangleCount(f.world);
        placedSeen[0] += kv.second.buildings.size();
        placedSeen[1] += kv.second.bushes.size();
        placedSeen[2] += kv.second.landmarks.size();
        // determinism: the second preparation is identical (same chunks, same parts)
        const auto it = again.find(kv.first);
        CHECK(it != again.end());
        if (it != again.end()) {
            CHECK(it->second.buildings.size() == kv.second.buildings.size());
            CHECK(it->second.flats.size() == kv.second.flats.size());
        }
    }
    for (int k = 0; k < 5; ++k)
        CHECK(flats[k] == fuhgl::render::triangleCount(*citySlabs[k]));
    CHECK(placedSeen[0] == w.cities[0].buildings.size());
    CHECK(placedSeen[1] == w.cities[0].bushes.size());
    CHECK(placedSeen[2] == w.cities[0].landmarks.size());

    // buildChunk: City* meshes appear across chunks, tagged Building* meshes somewhere
    bool builtCity = false;
    bool anyBuildingMesh = false;
    for (const auto& kv : parts) {
        const world::ChunkData d = world::buildChunk(w, sp, kv.first, &parts);
        for (const auto& m : d.meshes) {
            CHECK(m.city >= 0 && m.city < static_cast<int>(w.cities.size()) || m.city == -1);
            builtCity = builtCity || m.kind >= world::ChunkMeshKind::CityGround;
            anyBuildingMesh = anyBuildingMesh || (m.city >= 0 && m.cityBuilding >= 0);
        }
    }
    CHECK(builtCity); // the small world's city spans at least one chunk
    CHECK(anyBuildingMesh); // at least one chunk carries tagged placed objects

    // without the city parts map: no city meshes (the opt-in is the caller's decision)
    for (const auto& kv : parts) {
        const world::ChunkData d = world::buildChunk(w, sp, kv.first);
        for (const auto& m : d.meshes) CHECK(m.kind < world::ChunkMeshKind::CityGround);
        break;
    }
}

// C5: opt-in house pools — same placement, shared meshes, deterministic, streamable.
void testHousePooling() {
    auto make = [](int variants) {
        procedural::WorldGenParams wp;
        wp.mode = procedural::WorldGenParams::Mode::World;
        wp.seed = 7u;
        wp.worldSize = 200.f;
        wp.terrainGrid = 65;
        wp.erosionDroplets = 200;
        wp.thermalPasses = 1;
        wp.treeCount = 0;
        wp.bushCount = 0;
        wp.rockCount = 0;
        wp.clutterCount = 0;
        wp.settlementCount = 0;
        wp.cityCount = 1;
        wp.cityHouseVariants = variants;
        wp.stopAfter = procedural::WorldStage::Settlements;
        return procedural::generateWorld(wp);
    };
    const procedural::GeneratedWorld plain = make(0), pooled = make(2), pooled2 = make(2);
    if (plain.cities.empty() || pooled.cities.empty()) return; // seed with no city
    CHECK(plain.housePrototypes.empty()); // default: nothing pooled (old hashes unchanged)
    const auto& pb = pooled.cities[0].buildings;
    const auto& ub = plain.cities[0].buildings;
    CHECK(pb.size() == ub.size() && !pb.empty());
    CHECK(!pooled.housePrototypes.empty() && pooled.housePrototypes.size() < pb.size());

    std::size_t pooledBytes = 0, plainBytes = 0;
    auto bytesOf = [](const procedural::PlacedMesh& m) {
        std::size_t b = 0;
        for (const fuhgl::render::MeshData* d : {&m.mesh, &m.roofMesh, &m.detailMesh, &m.glassMesh,
                                                 &m.interiorMesh, &m.doorMesh})
            b += d->vertices.size() * 4 + d->indices.size() * 4;
        return b;
    };
    for (std::size_t i = 0; i < pb.size(); ++i) {
        CHECK(pb[i].housePrototype >= 0 && pb[i].housePrototype < static_cast<int>(pooled.housePrototypes.size()));
        CHECK(pb[i].mesh.vertexCount() == 0); // meshes live in the prototype
        CHECK(&pooled.houseOf(pb[i]) == &pooled.housePrototypes[static_cast<std::size_t>(pb[i].housePrototype)]);
        CHECK(pooled.houseOf(pb[i]).mesh.vertexCount() > 0);
        CHECK(pb[i].position.x == ub[i].position.x && pb[i].position.z == ub[i].position.z); // placement unchanged
        CHECK(plain.houseOf(ub[i]).mesh.vertexCount() > 0 && &plain.houseOf(ub[i]) == &ub[i]);
        pooledBytes += bytesOf(pb[i]);
        plainBytes += bytesOf(ub[i]);
    }
    for (const auto& proto : pooled.housePrototypes) pooledBytes += bytesOf(proto);
    CHECK(pooledBytes < plainBytes);
    std::fprintf(stderr, "house pooling: %zu houses, %zu prototypes, %.1f -> %.1f MiB\n", pb.size(),
                 pooled.housePrototypes.size(), plainBytes / 1048576.0, pooledBytes / 1048576.0);

    // deterministic (same seed + params -> same world) and different from the unpooled world
    CHECK(procedural::worldHash(pooled).hex() == procedural::worldHash(pooled2).hex());
    CHECK(procedural::worldHash(pooled).hex() != procedural::worldHash(plain).hex());

    // streaming: every house still yields its wall mesh (resolved through the prototype)
    world::StreamParams sp;
    sp.chunksPerSide = 8;
    sp.streamCities = true;
    auto wallMeshes = [&](const procedural::GeneratedWorld& w) {
        const auto parts = world::prepareCityChunks(w, sp);
        std::size_t n = 0;
        for (const auto& kv : parts) {
            const world::ChunkData d = world::buildChunk(w, sp, kv.first, &parts);
            for (const auto& m : d.meshes)
                if (m.kind == world::ChunkMeshKind::BuildingWalls && m.city >= 0) ++n;
        }
        return n;
    };
    const std::size_t walls = wallMeshes(pooled);
    CHECK(walls == wallMeshes(plain) && walls > 0);

    // C5b: instancedHouses — pooled houses leave the chunk meshes and become part instances
    world::StreamParams ip = sp;
    ip.instancedHouses = true;
    {
        const auto parts = world::prepareCityChunks(pooled, ip);
        std::size_t instances = 0, bakedWalls = 0;
        std::size_t expected = 0; // non-empty parts over all pooled houses (interiors off)
        for (const auto& pm : pb) {
            const procedural::PlacedMesh& pr = pooled.houseOf(pm);
            for (const fuhgl::render::MeshData* d : {&pr.mesh, &pr.roofMesh, &pr.detailMesh, &pr.glassMesh})
                if (d->vertexCount() > 0) ++expected;
        }
        for (const auto& kv : parts) {
            const world::ChunkData d = world::buildChunk(pooled, ip, kv.first, &parts);
            for (const world::ChunkInstances& ci : d.instances) {
                CHECK(world::isHouseProtoKey(ci.prototype));
                CHECK(world::housePrototypeOfKey(ci.prototype) < static_cast<int>(pooled.housePrototypes.size()));
                CHECK(world::housePartOfKey(ci.prototype) < 4);
                instances += ci.world.size();
            }
            for (const auto& m : d.meshes)
                if (m.kind == world::ChunkMeshKind::BuildingWalls && m.city >= 0) ++bakedWalls;
        }
        CHECK(instances == expected && instances > 0);
        // no baked house walls left: only the (never pooled) landmarks keep their baked walls
        std::size_t landmarkWalls = 0;
        for (const auto& lm : pooled.cities[0].landmarks)
            if (lm.mesh.vertexCount() > 0) ++landmarkWalls;
        CHECK(bakedWalls == landmarkWalls);
        // unpooled houses have no prototype: instancedHouses leaves them baked
        CHECK(wallMeshes(plain) > 0);
        const auto plainParts = world::prepareCityChunks(plain, ip);
        std::size_t plainInstances = 0;
        for (const auto& kv : plainParts)
            plainInstances += world::buildChunk(plain, ip, kv.first, &plainParts).instances.size();
        CHECK(plainInstances == 0);
        // key helpers round-trip
        CHECK(world::housePrototypeOfKey(world::houseProtoKey(5, 3)) == 5 &&
              world::housePartOfKey(world::houseProtoKey(5, 3)) == 3 && !world::isHouseProtoKey(12));
    }
}

} // namespace

void runWorldStreamingTests() {
    const procedural::GeneratedWorld& w = smallWorld();
    CHECK(w.gridW == 65 && w.gridH == 65);
    const int N = 4;

    // sample ranges: neighbours share their border sample, union covers the whole grid
    {
        int prevX1 = 0;
        for (int x = 0; x < N; ++x) {
            int x0, z0, x1, z1;
            world::chunkSampleRange(w, N, {x, 0}, x0, z0, x1, z1);
            CHECK(x0 == prevX1);
            CHECK(x1 > x0);
            prevX1 = x1;
        }
        CHECK(prevX1 == w.gridW - 1);
        fuhgl::math::Vec2 mn, mx;
        world::chunkRect(w, N, {1, 2}, mn, mx);
        const ChunkCoord c = world::chunkAt(w, N, 0.5f * (mn.x + mx.x), 0.5f * (mn.y + mx.y));
        CHECK(c.x == 1 && c.z == 2);
        CHECK(world::chunkAt(w, N, -1e6f, 1e6f) == (ChunkCoord{0, N - 1})); // clamped
    }

    // terrain patch: vertex count, border identity across LOD steps, skirts, upward normals
    {
        const MeshData a = world::chunkTerrainData(w, N, {0, 0}, 1, 0.f);
        CHECK(a.vertexCount() == 17u * 17u);
        CHECK(fuhgl::render::triangleCount(a) == 16u * 16u * 2u);
        for (std::size_t v = 0; v < a.vertexCount(); ++v) CHECK(a.vertices[v * kF + 4] > 0.f);
        // shared edge x = x1 of chunk (0,0) vs x = x0 of chunk (1,0) at a coarser step:
        // every vertex of the coarse edge exists with identical position + normal in the fine one
        const MeshData b = world::chunkTerrainData(w, N, {1, 0}, 4, 0.f);
        fuhgl::math::Vec2 mn, mx;
        world::chunkRect(w, N, {0, 0}, mn, mx);
        int matched = 0, edge = 0;
        for (std::size_t i = 0; i < b.vertexCount(); ++i) {
            const float* fb = &b.vertices[i * kF];
            if (std::abs(fb[0] - mx.x) > 1e-4f) continue;
            ++edge;
            for (std::size_t j = 0; j < a.vertexCount(); ++j) {
                const float* fa = &a.vertices[j * kF];
                if (std::abs(fa[0] - fb[0]) < 1e-4f && std::abs(fa[2] - fb[2]) < 1e-4f) {
                    bool same = true;
                    for (int k = 0; k < 9; ++k) same = same && std::abs(fa[k] - fb[k]) < 1e-5f;
                    if (same) ++matched;
                }
            }
        }
        CHECK(edge == 5); // 16 cells / step 4 + 1
        CHECK(matched == edge);
        const MeshData s = world::chunkTerrainData(w, N, {0, 0}, 1, 2.f);
        CHECK(s.vertexCount() == a.vertexCount() + 4u * 17u);
        CHECK(fuhgl::render::triangleCount(s) == fuhgl::render::triangleCount(a) + 4u * 16u * 4u);
    }

    // appendTransformed: translation, uniform scale, tint, index offset
    {
        MeshData src = fuhgl::render::shapes::boxData({1.f, 1.f, 1.f}, {1.f, 1.f, 1.f});
        MeshData dst;
        world::appendTransformed(dst, src, {10.f, 0.f, 0.f}, 0.f, 2.f, {0.5f, 1.f, 1.f});
        world::appendTransformed(dst, src, {0.f, 0.f, 0.f}, 1.f, 1.f);
        CHECK(dst.vertexCount() == 2 * src.vertexCount());
        CHECK(dst.indices.size() == 2 * src.indices.size());
        CHECK(dst.indices[src.indices.size()] == src.indices[0] + src.vertexCount());
        float minX = 1e9f;
        for (std::size_t v = 0; v < src.vertexCount(); ++v) minX = std::min(minX, dst.vertices[v * kF]);
        CHECK_NEAR(minX, 8.f, 1e-4f);
        CHECK_NEAR(dst.vertices[6], 0.5f, 1e-6f);
    }

    // buildChunk over the whole world: every placed object lands in exactly one chunk
    {
        world::StreamParams p;
        p.chunksPerSide = N;
        p.objectLods = 3;
        std::size_t treeTris = 0, terrainTris = 0, buildingWalls = 0;
        bool lodsShrink = true, distAsc = true;
        for (int z = 0; z < N; ++z)
            for (int x = 0; x < N; ++x) {
                const world::ChunkData d = world::buildChunk(w, p, {x, z});
                CHECK(!d.meshes.empty());
                CHECK(d.meshes.front().kind == ChunkMeshKind::Terrain);
                CHECK(d.meshes.front().lods.size() >= 3);
                CHECK(d.boundsMin.y <= d.boundsMax.y);
                for (const world::ChunkMeshData& m : d.meshes) {
                    CHECK(m.distances.size() + 1 == m.lods.size());
                    for (std::size_t i = 1; i < m.distances.size(); ++i) distAsc = distAsc && m.distances[i] > m.distances[i - 1];
                    for (std::size_t i = 1; i < m.lods.size(); ++i)
                        lodsShrink = lodsShrink && fuhgl::render::triangleCount(m.lods[i]) <
                                                       fuhgl::render::triangleCount(m.lods[i - 1]);
                    if (m.kind == ChunkMeshKind::Trees) treeTris += fuhgl::render::triangleCount(m.lods[0]);
                    if (m.kind == ChunkMeshKind::Terrain) terrainTris += fuhgl::render::triangleCount(m.lods[0]);
                    if (m.kind == ChunkMeshKind::BuildingWalls) {
                        ++buildingWalls;
                        CHECK(m.building >= 0 && m.building < static_cast<int>(w.buildings.size()));
                    }
                }
                CHECK(d.triangleCount(0) >= d.triangleCount(5)); // LOD clamped, coarser is smaller
            }
        CHECK(lodsShrink);
        CHECK(distAsc);
        CHECK(treeTris == sumTris(w.trees));
        CHECK(terrainTris >= static_cast<std::size_t>((w.gridW - 1) * (w.gridH - 1) * 2));
        std::size_t wallsExpected = 0;
        for (const auto& b : w.buildings) wallsExpected += b.mesh.vertexCount() > 0 ? 1 : 0;
        CHECK(buildingWalls == wallsExpected);
    }

    // far levels keep the shape: walls do not lose whole sides (the area stays), see objectLodError
    {
        const auto area = [](const MeshData& m) {
            float sum = 0.f;
            for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
                const auto at = [&](std::size_t k) {
                    const float* f = &m.vertices[m.indices[i + k] * kF];
                    return fuhgl::math::Vec3{f[0], f[1], f[2]};
                };
                sum += 0.5f * fuhgl::math::length(fuhgl::math::cross(at(1) - at(0), at(2) - at(0)));
            }
            return sum;
        };
        world::StreamParams p;
        p.chunksPerSide = N;
        p.lowPolyFarObjects = false; // keeps the index list
        float worst = 1.f, worstWithout = 1.f;
        for (float* result : {&worst, &worstWithout}) {
            for (int z = 0; z < N; ++z)
                for (int x = 0; x < N; ++x)
                    for (const auto& m : world::buildChunk(w, p, {x, z}).meshes)
                        if (m.kind == ChunkMeshKind::BuildingWalls)
                            for (const auto& lod : m.lods) *result = std::min(*result, area(lod) / area(m.lods.front()));
            p.objectLodError = 0.f; // second round: only the triangle count decides
        }
        std::printf("walls keep %.2f of their area, %.2f without a limit\n", worst, worstWithout);
        CHECK(worst > 0.9f);
        CHECK(worstWithout < worst);
    }

    // chunksInRadius: nearest first, chunk under the camera at distance 0
    {
        const fuhgl::math::Vec3 cam{-70.f, 5.f, -70.f};
        const auto list = world::chunksInRadius(w, N, cam, 50.f);
        CHECK(!list.empty());
        CHECK(list.front() == (ChunkCoord{0, 0}));
        CHECK_NEAR(world::chunkDistance(w, N, list.front(), cam), 0.f, 1e-5f);
        for (std::size_t i = 1; i < list.size(); ++i)
            CHECK(world::chunkDistance(w, N, list[i], cam) >= world::chunkDistance(w, N, list[i - 1], cam));
        CHECK(world::chunksInRadius(w, N, cam, 1e6f).size() == static_cast<std::size_t>(N * N));
    }

    // threaded scheduler: all requests finish, nearest-first hand-out, cancel, budget
    for (int threads : {0, 3}) {
        world::StreamParams p;
        p.chunksPerSide = N;
        p.workerThreads = threads;
        p.objectLods = 2;
        world::ChunkScheduler s(w, p);
        s.setFocus({70.f, 0.f, 70.f});
        for (int z = 0; z < N; ++z)
            for (int x = 0; x < N; ++x) s.request({x, z});
        s.request({0, 0}); // duplicate: ignored
        s.cancel({0, 0});
        CHECK(!s.inFlight({0, 0}));
        s.waitIdle();
        CHECK(s.queuedCount() == 0);
        CHECK(s.finishedCount() == static_cast<std::size_t>(N * N - 1));
        auto first = s.takeFinished(2);
        CHECK(first.size() == 2);
        CHECK(first[0].coord == (ChunkCoord{N - 1, N - 1})); // nearest to the focus
        auto rest = s.takeFinished(100);
        CHECK(rest.size() == static_cast<std::size_t>(N * N - 3));
        CHECK(s.finishedCount() == 0);
    }
    testCityStreaming();
    testHousePooling();
}
