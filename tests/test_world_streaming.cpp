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
}
