#include "fuhglgraphics/world/streaming.hpp"

#include "fuhglgraphics/world/simulation.hpp"

#ifndef FUHGL_MESH_UPLOAD_F51
#error "FuhGLCore with F51 (precomputed bounding sphere + sliced mesh upload) is required"
#endif

#include <fuhgl/render/simplify.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>

namespace fuhglgraphics::world {

using fuhgl::math::Vec2;
using fuhgl::math::Vec3;
using fuhgl::math::Vec4;
using fuhgl::render::MeshData;
using procedural::GeneratedWorld;
using procedural::PlacedMesh;

namespace {
constexpr int kF = MeshData::kFloatsPerVertex;

float hAt(const GeneratedWorld& w, int x, int z) {
    x = std::clamp(x, 0, w.gridW - 1);
    z = std::clamp(z, 0, w.gridH - 1);
    return w.heightmap[static_cast<std::size_t>(z) * w.gridW + x];
}
float sampleX(const GeneratedWorld& w, int i) { return -w.sizeX * 0.5f + i * w.sizeX / static_cast<float>(w.gridW - 1); }
float sampleZ(const GeneratedWorld& w, int j) { return -w.sizeZ * 0.5f + j * w.sizeZ / static_cast<float>(w.gridH - 1); }

bool validWorld(const GeneratedWorld& w) {
    return w.gridW >= 2 && w.gridH >= 2 &&
           w.heightmap.size() >= static_cast<std::size_t>(w.gridW) * w.gridH;
}

std::vector<float> distancesFrom(const std::vector<float>& steps, std::size_t count, float unit) {
    std::vector<float> d;
    float last = 1.f;
    for (std::size_t i = 0; i < count; ++i) {
        float f = i < steps.size() ? steps[i] : last * 2.f;
        if (!d.empty() && f * unit <= d.back()) f = d.back() / unit * 1.5f; // keep ascending
        d.push_back(f * unit);
        last = f;
    }
    return d;
}

void growBounds(const MeshData& m, Vec3& mn, Vec3& mx) {
    for (std::size_t v = 0; v < m.vertexCount(); ++v) {
        const float* f = &m.vertices[v * kF];
        mn = {std::min(mn.x, f[0]), std::min(mn.y, f[1]), std::min(mn.z, f[2])};
        mx = {std::max(mx.x, f[0]), std::max(mx.y, f[1]), std::max(mx.z, f[2])};
    }
}

/// F51: per-level bounding spheres, computed on the worker (the GL thread then skips the scan).
void fillSpheres(ChunkMeshData& md) {
    md.spheres.clear();
    md.spheres.reserve(md.lods.size());
    for (const MeshData& l : md.lods) md.spheres.push_back(fuhgl::render::computeBoundingSphere(l));
}

/// LOD chain for a batched / building mesh; coarsest level optionally faceted.
ChunkMeshData objectLods(MeshData&& base, ChunkMeshKind kind, int building, const StreamParams& p,
                         float unit) {
    ChunkMeshData out;
    out.kind = kind;
    out.building = building;
    const std::size_t baseTris = fuhgl::render::triangleCount(base);
    out.lods.push_back(std::move(base));
    if (p.objectLods > 1 && baseTris >= 16) {
        // incremental chain: each level is simplified from the previous one (much cheaper on
        // big batched chunk meshes than buildLodChain's always-from-level-0 strategy)
        const float ratio = std::clamp(p.objectLodRatio, 0.01f, 0.95f);
        for (int l = 1; l < std::min(p.objectLods, 8); ++l) {
            const std::size_t prev = fuhgl::render::triangleCount(out.lods.back());
            fuhgl::render::SimplifyOptions so;
            so.targetTriangles = std::max<std::size_t>(4, static_cast<std::size_t>(prev * ratio));
            MeshData m = fuhgl::render::simplifyMesh(out.lods.back(), so);
            const std::size_t got = fuhgl::render::triangleCount(m);
            if (got == 0 || got * 100 >= prev * 95) break; // no real gain
            out.lods.push_back(std::move(m));
        }
    }
    if (p.lowPolyFarObjects && out.lods.size() > 1)
        out.lods.back() = fuhgl::render::flatShaded(out.lods.back(), true);
    out.distances = distancesFrom(p.objectLodSteps, out.lods.size() - 1, unit);
    fillSpheres(out);
    return out;
}

/// Appends the triangles of `src` (world space) whose centroid lies in [mn, mx) (XZ).
void appendTrianglesInRect(MeshData& dst, const MeshData& src, const Vec2& mn, const Vec2& mx,
                           bool includeMaxX, bool includeMaxZ) {
    const std::size_t nTri = src.indices.empty() ? src.vertexCount() / 3 : src.indices.size() / 3;
    for (std::size_t t = 0; t < nTri; ++t) {
        unsigned idx[3];
        for (int k = 0; k < 3; ++k)
            idx[k] = src.indices.empty() ? static_cast<unsigned>(t * 3 + k) : src.indices[t * 3 + k];
        if (idx[0] >= src.vertexCount() || idx[1] >= src.vertexCount() || idx[2] >= src.vertexCount()) continue;
        float cx = 0.f, cz = 0.f;
        for (int k = 0; k < 3; ++k) { cx += src.vertices[idx[k] * kF + 0]; cz += src.vertices[idx[k] * kF + 2]; }
        cx /= 3.f; cz /= 3.f;
        const bool inX = cx >= mn.x && (cx < mx.x || (includeMaxX && cx <= mx.x));
        const bool inZ = cz >= mn.y && (cz < mx.y || (includeMaxZ && cz <= mx.y));
        if (!inX || !inZ) continue;
        for (int k = 0; k < 3; ++k) {
            dst.indices.push_back(static_cast<unsigned>(dst.vertexCount()));
            dst.vertices.insert(dst.vertices.end(), src.vertices.begin() + idx[k] * kF,
                                src.vertices.begin() + (idx[k] + 1) * kF);
        }
    }
}

} // namespace

const char* chunkMeshKindName(ChunkMeshKind k) {
    static const char* names[kChunkMeshKindCount] = {
        "terrain", "trees", "bushes", "rocks", "clutter", "road_props", "roads", "bridges",
        "building_walls", "building_roof", "building_detail", "building_glass",
        "city_ground", "city_roads", "city_pavements", "city_districts", "city_walls"};
    const int i = static_cast<int>(k);
    return i >= 0 && i < kChunkMeshKindCount ? names[i] : "?";
}

std::size_t ChunkData::byteSize() const {
    std::size_t b = 0;
    for (const ChunkMeshData& m : meshes)
        for (const MeshData& l : m.lods) b += l.vertices.size() * sizeof(float) + l.indices.size() * sizeof(unsigned int);
    for (const ChunkInstances& ci : instances) b += ci.world.size() * sizeof(fuhgl::math::Mat4);
    return b;
}

std::size_t ChunkData::triangleCount(int lod) const {
    std::size_t n = 0;
    for (const ChunkMeshData& m : meshes) {
        if (m.lods.empty()) continue;
        const int l = std::clamp(lod, 0, static_cast<int>(m.lods.size()) - 1);
        n += fuhgl::render::triangleCount(m.lods[static_cast<std::size_t>(l)]);
    }
    return n;
}

// ------------------------------------------------------------------------------------
// chunk geometry
// ------------------------------------------------------------------------------------

void chunkSampleRange(const GeneratedWorld& w, int n, ChunkCoord c, int& x0, int& z0, int& x1, int& z1) {
    n = std::max(n, 1);
    const int cx = w.gridW - 1, cz = w.gridH - 1;
    x0 = cx * c.x / n; x1 = cx * (c.x + 1) / n;
    z0 = cz * c.z / n; z1 = cz * (c.z + 1) / n;
}

void chunkRect(const GeneratedWorld& w, int n, ChunkCoord c, Vec2& mn, Vec2& mx) {
    int x0, z0, x1, z1;
    chunkSampleRange(w, n, c, x0, z0, x1, z1);
    mn = {sampleX(w, x0), sampleZ(w, z0)};
    mx = {sampleX(w, x1), sampleZ(w, z1)};
}

ChunkCoord chunkAt(const GeneratedWorld& w, int n, float x, float z) {
    n = std::max(n, 1);
    const float u = (x + w.sizeX * 0.5f) / std::max(w.sizeX, 1e-6f);
    const float v = (z + w.sizeZ * 0.5f) / std::max(w.sizeZ, 1e-6f);
    // sample-index based so it matches chunkSampleRange exactly
    const float fi = u * static_cast<float>(w.gridW - 1), fj = v * static_cast<float>(w.gridH - 1);
    ChunkCoord c{0, 0};
    for (int k = 0; k < n; ++k) {
        if (fi >= static_cast<float>((w.gridW - 1) * k / n)) c.x = k;
        if (fj >= static_cast<float>((w.gridH - 1) * k / n)) c.z = k;
    }
    return c;
}

float chunkDistance(const GeneratedWorld& w, int n, ChunkCoord c, const Vec3& cam) {
    Vec2 mn, mx;
    chunkRect(w, n, c, mn, mx);
    const float dx = std::max({mn.x - cam.x, 0.f, cam.x - mx.x});
    const float dz = std::max({mn.y - cam.z, 0.f, cam.z - mx.y});
    return std::sqrt(dx * dx + dz * dz);
}

std::vector<ChunkCoord> chunksInRadius(const GeneratedWorld& w, int n, const Vec3& cam, float radius) {
    std::vector<std::pair<float, ChunkCoord>> v;
    if (!validWorld(w)) return {};
    for (int z = 0; z < n; ++z)
        for (int x = 0; x < n; ++x) {
            const float d = chunkDistance(w, n, {x, z}, cam);
            if (d <= radius) v.push_back({d, {x, z}});
        }
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first < b.first : a.second < b.second;
    });
    std::vector<ChunkCoord> out;
    out.reserve(v.size());
    for (const auto& e : v) out.push_back(e.second);
    return out;
}

MeshData chunkTerrainData(const GeneratedWorld& w, int n, ChunkCoord c, int step, float skirtDepth,
                          float uvScale) {
    MeshData md;
    if (!validWorld(w)) return md;
    step = std::max(step, 1);
    int x0, z0, x1, z1;
    chunkSampleRange(w, n, c, x0, z0, x1, z1);
    std::vector<int> xs, zs;
    for (int i = x0; i < x1; i += step) xs.push_back(i);
    xs.push_back(x1);
    for (int j = z0; j < z1; j += step) zs.push_back(j);
    zs.push_back(z1);

    // same coloring as fuhgl::render::heightmapTerrainData (global height range)
    const auto mm = std::minmax_element(w.heightmap.begin(), w.heightmap.end());
    const float hMin = *mm.first, hRange = std::max(*mm.second - *mm.first, 1e-5f);
    const float stepX = w.sizeX / static_cast<float>(w.gridW - 1);
    const float stepZ = w.sizeZ / static_cast<float>(w.gridH - 1);
    const Vec3 lowC{0.23f, 0.35f, 0.16f}, highC{0.48f, 0.44f, 0.38f}, steepC{0.34f, 0.32f, 0.29f};

    auto vertex = [&](int i, int j, float yOffset) {
        const float hv = hAt(w, i, j);
        const float x = sampleX(w, i), z = sampleZ(w, j), y = hv * w.heightScale + yOffset;
        const float dx = (hAt(w, i + 1, j) - hAt(w, i - 1, j)) * w.heightScale;
        const float dz = (hAt(w, i, j + 1) - hAt(w, i, j - 1)) * w.heightScale;
        const Vec3 nn = fuhgl::math::normalize(Vec3{-dx / stepX, 2.f, -dz / stepZ});
        const float t = (hv - hMin) / hRange;
        Vec3 col{lowC.x + (highC.x - lowC.x) * t, lowC.y + (highC.y - lowC.y) * t, lowC.z + (highC.z - lowC.z) * t};
        const float steep = std::clamp((0.78f - nn.y) / 0.28f, 0.f, 1.f);
        col = {col.x + (steepC.x - col.x) * steep, col.y + (steepC.y - col.y) * steep,
               col.z + (steepC.z - col.z) * steep};
        const float v[kF] = {x, y, z, nn.x, nn.y, nn.z, col.x, col.y, col.z, x * uvScale, z * uvScale};
        md.vertices.insert(md.vertices.end(), v, v + kF);
        return static_cast<unsigned>(md.vertexCount() - 1);
    };

    const int W = static_cast<int>(xs.size()), H = static_cast<int>(zs.size());
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) vertex(xs[static_cast<std::size_t>(i)], zs[static_cast<std::size_t>(j)], 0.f);
    for (int j = 0; j < H - 1; ++j)
        for (int i = 0; i < W - 1; ++i) {
            const unsigned v00 = static_cast<unsigned>(j * W + i), v10 = v00 + 1;
            const unsigned v01 = v00 + static_cast<unsigned>(W), v11 = v01 + 1;
            md.indices.insert(md.indices.end(), {v00, v01, v11, v00, v11, v10}); // CCW from +Y
        }

    if (skirtDepth > 0.f) {
        // edges as sequences of grid indices (top vertices), each gets a lowered copy
        auto skirt = [&](const std::vector<unsigned>& top) {
            std::vector<unsigned> bottom;
            bottom.reserve(top.size());
            for (unsigned t : top) {
                const float* f = &md.vertices[t * kF];
                float v[kF];
                std::copy(f, f + kF, v);
                v[1] -= skirtDepth;
                md.vertices.insert(md.vertices.end(), v, v + kF);
                bottom.push_back(static_cast<unsigned>(md.vertexCount() - 1));
            }
            for (std::size_t k = 0; k + 1 < top.size(); ++k) {
                const unsigned a = top[k], b = top[k + 1], a2 = bottom[k], b2 = bottom[k + 1];
                md.indices.insert(md.indices.end(), {a, b, b2, a, b2, a2});   // one side
                md.indices.insert(md.indices.end(), {a, b2, b, a, a2, b2});   // other side
            }
        };
        std::vector<unsigned> e;
        for (int i = 0; i < W; ++i) e.push_back(static_cast<unsigned>(i));
        skirt(e);
        e.clear();
        for (int i = 0; i < W; ++i) e.push_back(static_cast<unsigned>((H - 1) * W + i));
        skirt(e);
        e.clear();
        for (int j = 0; j < H; ++j) e.push_back(static_cast<unsigned>(j * W));
        skirt(e);
        e.clear();
        for (int j = 0; j < H; ++j) e.push_back(static_cast<unsigned>(j * W + W - 1));
        skirt(e);
    }
    return md;
}

void appendTransformed(MeshData& dst, const MeshData& src, const Vec3& position, float rotY,
                       float scale, const Vec3& tint) {
    const fuhgl::math::Mat4 m = fuhgl::math::translate(position) * fuhgl::math::rotateY(rotY) *
                                fuhgl::math::scale(Vec3{scale, scale, scale});
    const fuhgl::math::Mat4 r = fuhgl::math::rotateY(rotY);
    const unsigned base = static_cast<unsigned>(dst.vertexCount());
    for (std::size_t v = 0; v < src.vertexCount(); ++v) {
        const float* f = &src.vertices[v * kF];
        const Vec4 p = m * Vec4(f[0], f[1], f[2], 1.f);
        const Vec4 nn = r * Vec4(f[3], f[4], f[5], 0.f);
        const float o[kF] = {p.x, p.y, p.z, nn.x, nn.y, nn.z,
                             f[6] * tint.x, f[7] * tint.y, f[8] * tint.z, f[9], f[10]};
        dst.vertices.insert(dst.vertices.end(), o, o + kF);
    }
    if (src.indices.empty()) {
        for (std::size_t i = 0; i + 2 < src.vertexCount(); i += 3)
            for (int k = 0; k < 3; ++k) dst.indices.push_back(base + static_cast<unsigned>(i + k));
    } else {
        for (unsigned i : src.indices)
            if (i < src.vertexCount()) dst.indices.push_back(base + i);
    }
}

std::map<ChunkCoord, CityChunkParts> prepareCityChunks(const GeneratedWorld& world,
                                                       const StreamParams& params) {
    std::map<ChunkCoord, CityChunkParts> parts;
    if (!params.streamCities || !validWorld(world)) return parts;
    const int n = std::max(params.chunksPerSide, 1);
    // single triangle -> dst (world-space vertices are copied whole)
    auto appendTriangle = [](fuhgl::render::MeshData& dst, const fuhgl::render::MeshData& src,
                             unsigned a, unsigned b, unsigned c2) {
        for (unsigned i : {a, b, c2}) {
            dst.indices.push_back(dst.vertexCount());
            dst.vertices.insert(dst.vertices.end(), src.vertices.begin() + i * 11,
                                src.vertices.begin() + (i + 1) * 11);
        }
    };
    for (std::size_t ci = 0; ci < world.cities.size(); ++ci) {
        const procedural::PlacedCity& city = world.cities[ci];
        // static slabs: city-local -> world once, then distribute the triangles by centroid
        auto slab = [&](const fuhgl::render::MeshData& local, ChunkMeshKind kind) {
            if (local.vertexCount() == 0) return;
            fuhgl::render::MeshData worldSpace; // city-local -> world (origin only)
            appendTransformed(worldSpace, local, city.origin, 0.f, 1.f);
            const std::size_t nTri = worldSpace.indices.empty() ? worldSpace.vertexCount() / 3
                                                                : worldSpace.indices.size() / 3;
            std::map<std::pair<ChunkCoord, int>, fuhgl::render::MeshData> cut; // (chunk, kind) -> tris
            for (std::size_t t = 0; t < nTri; ++t) {
                unsigned idx[3];
                for (int k = 0; k < 3; ++k)
                    idx[k] = worldSpace.indices.empty() ? static_cast<unsigned>(t * 3 + k)
                                                        : worldSpace.indices[t * 3 + k];
                if (idx[0] >= worldSpace.vertexCount() || idx[1] >= worldSpace.vertexCount() ||
                    idx[2] >= worldSpace.vertexCount())
                    continue;
                const float cx = (worldSpace.vertices[idx[0] * 11] + worldSpace.vertices[idx[1] * 11] +
                                  worldSpace.vertices[idx[2] * 11]) / 3.f;
                const float cz = (worldSpace.vertices[idx[0] * 11 + 2] + worldSpace.vertices[idx[1] * 11 + 2] +
                                  worldSpace.vertices[idx[2] * 11 + 2]) / 3.f;
                const ChunkCoord cc = chunkAt(world, n, cx, cz);
                appendTriangle(cut[{cc, static_cast<int>(kind)}], worldSpace, idx[0], idx[1], idx[2]);
            }
            for (auto& kv : cut) {
                if (kv.second.indices.empty()) continue;
                CityChunkParts::Flat& flat = parts[kv.first.first].flats.emplace_back();
                flat.kind = static_cast<ChunkMeshKind>(kv.first.second);
                flat.world = std::move(kv.second);
            }
        };
        slab(city.ground, ChunkMeshKind::CityGround);
        slab(city.roads, ChunkMeshKind::CityRoads);
        slab(city.pavements, ChunkMeshKind::CityPavements);
        slab(city.districts, ChunkMeshKind::CityDistricts);
        slab(city.walls, ChunkMeshKind::CityWalls);
        // placed city objects: bush/landmark/building lists keep their PlacedMesh in the city
        auto placed = [&](const std::vector<procedural::PlacedMesh>& list,
                          std::vector<CityChunkParts::Placed> CityChunkParts::*slot) {
            for (std::size_t i = 0; i < list.size(); ++i) {
                const procedural::PlacedMesh& pm = list[i];
                CityChunkParts::Placed pl{static_cast<int>(ci), static_cast<int>(i), &pm};
                (parts[chunkAt(world, n, city.origin.x + pm.position.x, city.origin.z + pm.position.z)]
                     .*slot)
                    .push_back(std::move(pl));
            }
        };
        placed(city.buildings, &CityChunkParts::buildings);
        placed(city.bushes, &CityChunkParts::bushes);
        placed(city.landmarks, &CityChunkParts::landmarks);
    }
    return parts;
}

namespace {

// C5b: the mesh and chunk kind of one house part (0 walls, 1 roof, 2 details, 3 glass, 4 interior, 5 doors)
const MeshData& housePartMesh(const PlacedMesh& proto, int part, ChunkMeshKind& kind) {
    switch (part) {
    case 0: kind = ChunkMeshKind::BuildingWalls; return proto.mesh;
    case 1: kind = ChunkMeshKind::BuildingRoof; return proto.roofMesh;
    case 2: kind = ChunkMeshKind::BuildingDetail; return proto.detailMesh;
    case 3: kind = ChunkMeshKind::BuildingGlass; return proto.glassMesh;
    case 4: kind = ChunkMeshKind::BuildingDetail; return proto.interiorMesh;
    default: kind = ChunkMeshKind::BuildingDetail; return proto.doorMesh;
    }
}

/// C5b: records one house as instances of its prototype parts (same transform as appendTransformed).
void addHouseInstances(ChunkData& out, const GeneratedWorld& w, const PlacedMesh& pm, const Vec3& worldPos,
                       bool interiors) {
    const PlacedMesh& proto = w.houseOf(pm);
    const fuhgl::math::Mat4 xf = fuhgl::math::translate(worldPos) * fuhgl::math::rotateY(pm.rotY) *
                                 fuhgl::math::scale(Vec3{pm.scale, pm.scale, pm.scale});
    for (int part = 0; part < kHousePartCount; ++part) {
        if (part >= 4 && !interiors) break;
        ChunkMeshKind kind;
        if (housePartMesh(proto, part, kind).vertexCount() == 0) continue;
        const int key = houseProtoKey(pm.housePrototype, part);
        ChunkInstances* ci = nullptr;
        for (ChunkInstances& e : out.instances)
            if (e.prototype == key) ci = &e;
        if (!ci) {
            out.instances.push_back({key, kind, {}});
            ci = &out.instances.back();
        }
        ci->world.push_back(xf);
    }
    // the chunk bounds follow the house position (the batches are culled per instance)
    out.boundsMin = {std::min(out.boundsMin.x, worldPos.x), std::min(out.boundsMin.y, worldPos.y),
                     std::min(out.boundsMin.z, worldPos.z)};
    out.boundsMax = {std::max(out.boundsMax.x, worldPos.x), std::max(out.boundsMax.y, worldPos.y),
                     std::max(out.boundsMax.z, worldPos.z)};
}

} // namespace

ChunkData buildChunk(const GeneratedWorld& w, const StreamParams& p, ChunkCoord c,
                     const std::map<ChunkCoord, CityChunkParts>* cityParts) {
    ChunkData out;
    out.coord = c;
    if (!validWorld(w)) return out;
    const int n = std::max(p.chunksPerSide, 1);
    Vec2 rmn, rmx;
    chunkRect(w, n, c, rmn, rmx);
    const float chunkSize = std::max(rmx.x - rmn.x, rmx.y - rmn.y);
    const float cell = std::max(w.sizeX / (w.gridW - 1), w.sizeZ / (w.gridH - 1));
    out.boundsMin = {rmn.x, 1e30f, rmn.y};
    out.boundsMax = {rmx.x, -1e30f, rmx.y};

    // --- terrain LODs ---
    {
        ChunkMeshData t;
        t.kind = ChunkMeshKind::Terrain;
        int x0, z0, x1, z1;
        chunkSampleRange(w, n, c, x0, z0, x1, z1);
        const int cells = std::max(x1 - x0, z1 - z0);
        for (int l = 0; l < std::clamp(p.terrainLods, 1, 8); ++l) {
            const int step = 1 << l;
            if (l > 0 && step > cells) break; // patch would collapse to one quad or less
            // deeper skirts for coarser levels (bigger possible gap to the neighbour)
            const float skirt = p.skirtDepth > 0.f ? p.skirtDepth * step
                                                   : 0.02f * w.heightScale + cell * step;
            t.lods.push_back(chunkTerrainData(w, n, c, step, skirt));
        }
        t.distances = distancesFrom(p.terrainLodSteps, t.lods.size() - 1, chunkSize);
        growBounds(t.lods.front(), out.boundsMin, out.boundsMax);
        out.meshes.push_back(std::move(t));
    }

    auto inChunk = [&](const Vec3& pos) { return chunkAt(w, n, pos.x, pos.z) == c; };
    float unit = chunkSize;
    auto batch = [&](const std::vector<PlacedMesh>& list, ChunkMeshKind kind) {
        MeshData merged;
        const bool vegetation = kind == ChunkMeshKind::Trees || kind == ChunkMeshKind::Bushes;
        std::uint32_t placement = kind == ChunkMeshKind::Bushes ? kBushIdBase : 0u;
        for (const PlacedMesh& pm : list) {
            const std::uint32_t placementId = placement++;
            if (!inChunk(pm.position)) continue;
            if (p.instancedVegetation && vegetation && pm.prototype >= 0) {
                // C3c: an instance of the shared prototype (same transform as appendTransformed)
                ChunkInstances* ci = nullptr;
                for (ChunkInstances& e : out.instances)
                    if (e.prototype == pm.prototype) ci = &e;
                if (!ci) {
                    out.instances.push_back({pm.prototype, kind, {}});
                    ci = &out.instances.back();
                }
                ci->world.push_back(fuhgl::math::translate(pm.position) * fuhgl::math::rotateY(pm.rotY) *
                                    fuhgl::math::scale(Vec3{pm.scale, pm.scale, pm.scale}));
                ci->ids.push_back(placementId);
                continue;
            }
            appendTransformed(merged, w.meshOf(pm), pm.position, pm.rotY, pm.scale, pm.tint);
        }
        if (merged.indices.empty()) return;
        growBounds(merged, out.boundsMin, out.boundsMax);
        out.meshes.push_back(objectLods(std::move(merged), kind, -1, p, unit));
    };
    batch(w.trees, ChunkMeshKind::Trees);
    batch(w.bushes, ChunkMeshKind::Bushes);
    batch(w.rocks, ChunkMeshKind::Rocks);
    batch(w.roadProps, ChunkMeshKind::RoadProps);
    {
        MeshData merged;
        for (const procedural::ClutterItem& ci : w.clutter)
            if (inChunk(ci.position)) appendTransformed(merged, ci.mesh, ci.position, ci.rotY, ci.scale);
        if (!merged.indices.empty()) {
            // clutter is tiny and drawn only near the camera: no LOD chain needed
            ChunkMeshData m;
            m.kind = ChunkMeshKind::Clutter;
            m.lods.push_back(std::move(merged));
            out.meshes.push_back(std::move(m));
        }
    }
    // road / bridge ribbons are world-space meshes: cut by triangle centroid
    const bool lastX = c.x == n - 1, lastZ = c.z == n - 1;
    auto ribbon = [&](const MeshData& src, ChunkMeshKind kind) {
        if (src.vertexCount() == 0) return;
        MeshData part;
        appendTrianglesInRect(part, src, rmn, rmx, lastX, lastZ);
        if (part.indices.empty()) return;
        growBounds(part, out.boundsMin, out.boundsMax);
        ChunkMeshData m;
        m.kind = kind;
        m.lods.push_back(std::move(part)); // ribbons hug the terrain: keep full detail
        out.meshes.push_back(std::move(m));
    };
    if (w.mode != procedural::WorldGenParams::Mode::City) ribbon(w.roads, ChunkMeshKind::Roads);
    ribbon(w.bridges, ChunkMeshKind::Bridges);

    // buildings: individual (facade/roof texture per house), local mesh -> world space; or
    // batched per part and material (batchBuildings: walls per facade, roofs per covering)
    struct BuildingBatch { MeshData mesh; int representative = -1; };
    std::map<std::pair<int, int>, BuildingBatch> batches; // (kind, material) -> batch
    for (std::size_t b = 0; b < w.buildings.size(); ++b) {
        const PlacedMesh& pm = w.buildings[b];
        if (!inChunk(pm.position)) continue;
        if (p.instancedHouses && pm.housePrototype >= 0) { // C5b: instance of the shared prototype
            addHouseInstances(out, w, pm, pm.position, p.includeBuildingInteriors);
            continue;
        }
        const PlacedMesh& hs = w.houseOf(pm); // C5: own or shared prototype meshes
        auto part = [&](const MeshData& src, ChunkMeshKind kind) {
            if (src.vertexCount() == 0) return;
            if (p.batchBuildings) {
                const int material = kind == ChunkMeshKind::BuildingWalls  ? pm.facade
                                     : kind == ChunkMeshKind::BuildingRoof ? pm.roofMaterial
                                                                           : 0;
                BuildingBatch& bb = batches[{static_cast<int>(kind), material}];
                if (bb.representative < 0) bb.representative = static_cast<int>(b);
                appendTransformed(bb.mesh, src, pm.position, pm.rotY, pm.scale, pm.tint);
                return;
            }
            MeshData m;
            appendTransformed(m, src, pm.position, pm.rotY, pm.scale, pm.tint);
            growBounds(m, out.boundsMin, out.boundsMax);
            out.meshes.push_back(objectLods(std::move(m), kind, static_cast<int>(b), p, unit));
        };
        part(hs.mesh, ChunkMeshKind::BuildingWalls);
        part(hs.roofMesh, ChunkMeshKind::BuildingRoof);
        part(hs.detailMesh, ChunkMeshKind::BuildingDetail);
        part(hs.glassMesh, ChunkMeshKind::BuildingGlass);
        if (p.includeBuildingInteriors) {
            part(hs.interiorMesh, ChunkMeshKind::BuildingDetail);
            part(hs.doorMesh, ChunkMeshKind::BuildingDetail);
        }
    }
    if (!batches.empty()) {
        // details and glass vanish at their draw distance anyway: one level, no simplification
        StreamParams single = p;
        single.objectLods = 1;
        for (auto& kv : batches) { // std::map: deterministic order (kind, material)
            const auto kind = static_cast<ChunkMeshKind>(kv.first.first);
            const bool fine = kind == ChunkMeshKind::BuildingDetail || kind == ChunkMeshKind::BuildingGlass;
            growBounds(kv.second.mesh, out.boundsMin, out.boundsMax);
            out.meshes.push_back(objectLods(std::move(kv.second.mesh), kind, kv.second.representative,
                                            fine ? single : p, unit));
        }
    }

    // --- C4: streamed city parts (pre-cut in prepareCityChunks, read-only) ---
    if (cityParts) {
        const auto it = cityParts->find(c);
        if (it != cityParts->end()) {
            for (const CityChunkParts::Flat& f : it->second.flats) {
                if (f.world.indices.empty()) continue;
                growBounds(f.world, out.boundsMin, out.boundsMax);
                fuhgl::render::MeshData src = f.world; // shared cache part: copy for the LOD build
                out.meshes.push_back(objectLods(std::move(src), f.kind, -1, p, unit));
            }
            auto cityPart = [&](const CityChunkParts::Placed& pl, bool bushOnly) {
                const procedural::PlacedMesh& pm = *pl.pm;
                const Vec3 worldPos{w.cities[static_cast<std::size_t>(pl.city)].origin.x + pm.position.x,
                                    w.cities[static_cast<std::size_t>(pl.city)].origin.y + pm.position.y,
                                    w.cities[static_cast<std::size_t>(pl.city)].origin.z + pm.position.z};
                if (!inChunk(worldPos)) return; // safety: prepare used the same rule
                if (bushOnly) { // park greenery: one mesh, the Bushes kind/material
                    MeshData m;
                    appendTransformed(m, pm.mesh, worldPos, pm.rotY, pm.scale, pm.tint);
                    if (m.indices.empty()) return;
                    growBounds(m, out.boundsMin, out.boundsMax);
                    out.meshes.push_back(objectLods(std::move(m), ChunkMeshKind::Bushes, -1, p, unit));
                    return;
                }
                if (p.instancedHouses && pm.housePrototype >= 0) { // C5b: instance of the shared prototype
                    addHouseInstances(out, w, pm, worldPos, false);
                    return;
                }
                auto part = [&](const MeshData& src, ChunkMeshKind kind) {
                    if (src.vertexCount() == 0) return;
                    MeshData m;
                    appendTransformed(m, src, worldPos, pm.rotY, pm.scale, pm.tint);
                    growBounds(m, out.boundsMin, out.boundsMax);
                    ChunkMeshData md = objectLods(std::move(m), kind, -1, p, unit);
                    md.city = pl.city;
                    md.cityBuilding = pl.index;
                    out.meshes.push_back(std::move(md));
                };
                const procedural::PlacedMesh& hs = w.houseOf(pm); // C5: own or shared prototype meshes
                part(hs.mesh, ChunkMeshKind::BuildingWalls);
                part(hs.roofMesh, ChunkMeshKind::BuildingRoof);
                part(hs.detailMesh, ChunkMeshKind::BuildingDetail);
                part(hs.glassMesh, ChunkMeshKind::BuildingGlass);
            };
            for (const CityChunkParts::Placed& pl : it->second.buildings) cityPart(pl, false);
            for (const CityChunkParts::Placed& pl : it->second.landmarks) cityPart(pl, false);
            for (const CityChunkParts::Placed& pl : it->second.bushes) cityPart(pl, true);
        }
    }
    if (out.boundsMin.y > out.boundsMax.y) out.boundsMin.y = out.boundsMax.y = 0.f;
    for (ChunkMeshData& m : out.meshes) // F51: spheres for the meshes that skipped objectLods (terrain, ...)
        if (m.spheres.size() != m.lods.size()) fillSpheres(m);
    return out;
}

// ------------------------------------------------------------------------------------
// ChunkScheduler
// ------------------------------------------------------------------------------------

ChunkScheduler::ChunkScheduler(const GeneratedWorld& world, StreamParams params,
                               std::shared_ptr<const std::map<ChunkCoord, CityChunkParts>> cityParts)
    : world_(world), params_(std::move(params)), cityParts_(std::move(cityParts)) {
    params_.chunksPerSide = std::max(params_.chunksPerSide, 1);
    params_.unloadRadius = std::max(params_.unloadRadius, params_.loadRadius);
    params_.uploadsPerFrame = std::max(params_.uploadsPerFrame, 1);
    const int threads = std::clamp(params_.workerThreads, 0, 16);
    for (int i = 0; i < threads; ++i) workers_.emplace_back([this] { workerLoop(); });
}

ChunkScheduler::~ChunkScheduler() {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        stop_ = true;
        queue_.clear();
    }
    cv_.notify_all();
    for (std::thread& t : workers_) t.join();
}

void ChunkScheduler::request(ChunkCoord c) {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        cancelled_.erase(c); // re-requested while building -> keep the result
        if (building_.count(c) || finished_.count(c)) return;
        if (std::find(queue_.begin(), queue_.end(), c) != queue_.end()) return;
        queue_.push_back(c);
    }
    cv_.notify_one();
}

void ChunkScheduler::cancel(ChunkCoord c) {
    std::lock_guard<std::mutex> lk(mutex_);
    queue_.erase(std::remove(queue_.begin(), queue_.end(), c), queue_.end());
    finished_.erase(c);
    if (building_.count(c)) cancelled_.insert(c);
}

void ChunkScheduler::setFocus(const Vec3& camPos) {
    std::lock_guard<std::mutex> lk(mutex_);
    focus_ = camPos;
}

bool ChunkScheduler::inFlight(ChunkCoord c) const {
    std::lock_guard<std::mutex> lk(mutex_);
    if (finished_.count(c)) return true;
    if (building_.count(c) && !cancelled_.count(c)) return true;
    return std::find(queue_.begin(), queue_.end(), c) != queue_.end();
}

std::size_t ChunkScheduler::queuedCount() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return queue_.size() + building_.size();
}

std::size_t ChunkScheduler::finishedCount() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return finished_.size();
}

bool ChunkScheduler::popNearestLocked(ChunkCoord& out) {
    if (queue_.empty()) return false;
    std::size_t best = 0;
    float bd = 1e30f;
    for (std::size_t i = 0; i < queue_.size(); ++i) {
        const float d = chunkDistance(world_, params_.chunksPerSide, queue_[i], focus_);
        if (d < bd) { bd = d; best = i; }
    }
    out = queue_[best];
    queue_.erase(queue_.begin() + static_cast<std::ptrdiff_t>(best));
    building_.insert(out);
    return true;
}

void ChunkScheduler::workerLoop() {
    for (;;) {
        ChunkCoord c;
        {
            std::unique_lock<std::mutex> lk(mutex_);
            cv_.wait(lk, [this] { return stop_ || !queue_.empty(); });
            if (stop_) return;
            if (!popNearestLocked(c)) continue;
        }
        const auto t0 = std::chrono::steady_clock::now();
        ChunkData d = buildChunk(world_, params_, c, cityParts_.get());
        d.buildMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
        {
            std::lock_guard<std::mutex> lk(mutex_);
            building_.erase(c);
            if (cancelled_.erase(c) == 0 && !stop_) finished_[c] = std::move(d);
            if (queue_.empty() && building_.empty()) idleCv_.notify_all();
        }
    }
}

std::vector<ChunkData> ChunkScheduler::takeFinished(std::size_t max) {
    if (workers_.empty()) {
        // synchronous mode: build up to `max` chunks right here
        for (std::size_t i = 0; i < max; ++i) {
            ChunkCoord c;
            {
                std::lock_guard<std::mutex> lk(mutex_);
                if (!popNearestLocked(c)) break;
            }
            const auto tb = std::chrono::steady_clock::now();
            ChunkData d = buildChunk(world_, params_, c, cityParts_.get());
            d.buildMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - tb).count();
            std::lock_guard<std::mutex> lk(mutex_);
            building_.erase(c);
            if (cancelled_.erase(c) == 0) finished_[c] = std::move(d);
        }
    }
    std::lock_guard<std::mutex> lk(mutex_);
    std::vector<std::pair<float, ChunkCoord>> order;
    for (const auto& kv : finished_)
        order.push_back({chunkDistance(world_, params_.chunksPerSide, kv.first, focus_), kv.first});
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first < b.first : a.second < b.second;
    });
    std::vector<ChunkData> out;
    for (std::size_t i = 0; i < order.size() && out.size() < max; ++i) {
        auto it = finished_.find(order[i].second);
        out.push_back(std::move(it->second));
        finished_.erase(it);
    }
    return out;
}

void ChunkScheduler::waitIdle() {
    if (workers_.empty()) {
        // synchronous: drain the queue into finished_
        for (;;) {
            ChunkCoord c;
            {
                std::lock_guard<std::mutex> lk(mutex_);
                if (!popNearestLocked(c)) return;
            }
            const auto tb = std::chrono::steady_clock::now();
            ChunkData d = buildChunk(world_, params_, c, cityParts_.get());
            d.buildMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - tb).count();
            std::lock_guard<std::mutex> lk(mutex_);
            building_.erase(c);
            if (cancelled_.erase(c) == 0) finished_[c] = std::move(d);
        }
    }
    std::unique_lock<std::mutex> lk(mutex_);
    idleCv_.wait(lk, [this] { return queue_.empty() && building_.empty(); });
}

// ------------------------------------------------------------------------------------
// WorldStreamer
// ------------------------------------------------------------------------------------

WorldStreamer::WorldStreamer(const GeneratedWorld& world, scene::Node& parent, StreamParams params)
    : world_(world), parent_(parent) {
    // C4: cut the cities into chunk parts ONCE (before the scheduler workers start); they
    // are read-only from here on
    StreamParams sp = params;
    std::shared_ptr<const std::map<ChunkCoord, CityChunkParts>> cityParts;
    if (sp.streamCities && !world.cities.empty())
        cityParts = std::make_shared<const std::map<ChunkCoord, CityChunkParts>>(
            prepareCityChunks(world, sp));
    scheduler_ = std::make_unique<ChunkScheduler>(world, std::move(sp), std::move(cityParts));
    // C3c/C5b: placements per batch key (sizes the batches once) + the default preset
    for (const auto* list : {&world.trees, &world.bushes})
        for (const procedural::PlacedMesh& pm : *list)
            if (pm.prototype >= 0 && pm.prototype < static_cast<int>(world.vegetationPrototypes.size()))
                ++protoPlacements_[pm.prototype];
    auto countHouse = [&](const procedural::PlacedMesh& pm) {
        if (pm.housePrototype < 0 || pm.housePrototype >= static_cast<int>(world.housePrototypes.size())) return;
        const procedural::PlacedMesh& proto = world.housePrototypes[static_cast<std::size_t>(pm.housePrototype)];
        for (int part = 0; part < kHousePartCount; ++part) {
            ChunkMeshKind kind;
            if (housePartMesh(proto, part, kind).vertexCount() > 0) ++protoPlacements_[houseProtoKey(pm.housePrototype, part)];
        }
    };
    for (const procedural::PlacedMesh& pm : world.buildings) countHouse(pm);
    for (const procedural::PlacedCity& city : world.cities)
        for (const procedural::PlacedMesh& pm : city.buildings) countHouse(pm);
    vegMaterial_.builtinShader = true;
    vegMaterial_.roughness = 0.9f;
    charMaterial_.builtinShader = true; // 12e: burnt-down plants stay as dark, matte remains
    charMaterial_.albedo = {0.06f, 0.05f, 0.045f};
    charMaterial_.roughness = 0.95f;
    if ((scheduler_->params().instancedVegetation && !world.vegetationPrototypes.empty()) ||
        (scheduler_->params().instancedHouses && !world.housePrototypes.empty()))
        protoWorker_ = std::thread([this] { protoWorkerLoop(); });
}

void WorldStreamer::protoWorkerLoop() {
    const StreamParams& p = scheduler_->params();
    Vec2 mn, mx;
    chunkRect(world_, p.chunksPerSide, ChunkCoord{0, 0}, mn, mx);
    const float unit = std::max(mx.x - mn.x, mx.y - mn.y);
    for (;;) {
        int id = -1;
        ChunkMeshKind kind = ChunkMeshKind::Trees;
        {
            std::unique_lock<std::mutex> lk(protoMutex_);
            protoCv_.wait(lk, [this] { return protoStop_ || !protoQueue_.empty(); });
            if (protoStop_) return;
            id = protoQueue_.front();
            protoQueue_.pop_front();
        }
        // same LOD policy as the batched objects
        MeshData src;
        if (isHouseProtoKey(id)) { // C5b: one part of a shared house prototype
            const int hp = housePrototypeOfKey(id);
            if (hp >= 0 && hp < static_cast<int>(world_.housePrototypes.size()))
                src = housePartMesh(world_.housePrototypes[static_cast<std::size_t>(hp)], housePartOfKey(id), kind);
        } else {
            src = world_.vegetationPrototypes[static_cast<std::size_t>(id)];
        }
        ChunkMeshData md = objectLods(std::move(src), kind, -1, p, unit);
        std::lock_guard<std::mutex> lk(protoMutex_);
        protoReady_[id] = std::move(md);
    }
}

WorldStreamer::~WorldStreamer() {
    {
        std::lock_guard<std::mutex> lk(protoMutex_);
        protoStop_ = true;
    }
    protoCv_.notify_all();
    if (protoWorker_.joinable()) protoWorker_.join();
    std::vector<ChunkCoord> all;
    for (const auto& kv : resident_) all.push_back(kv.first);
    for (ChunkCoord c : all) unload(c);
}

std::size_t WorldStreamer::residentMeshCount() const {
    std::size_t n = 0;
    for (const auto& kv : resident_) n += kv.second.meshCount;
    return n;
}

std::size_t WorldStreamer::incompleteResidentCount() const {
    std::size_t n = 0;
    for (const auto& kv : resident_) n += kv.second.meshCount != kv.second.expectedMeshes ? 1u : 0u;
    return n;
}

void WorldStreamer::setGpuRegistry(gpu::GpuResourceRegistry* registry) { registry_ = registry; }

bool WorldStreamer::uploadPiece(Staging& st) {
    // one LOD level of one ChunkMeshData per call (finest granularity for the time budget);
    // with uploadSliceBytes one slice of a level's buffers per call (F51)
    while (st.next < st.data.meshes.size() && st.data.meshes[st.next].lods.empty()) {
        st.meshes.emplace_back();
        ++st.next;
    }
    if (st.next >= st.data.meshes.size()) return false;
    const ChunkMeshData& md = st.data.meshes[st.next];
    if (st.meshes.size() <= st.next) st.meshes.emplace_back();
    std::vector<fuhgl::render::Mesh>& levels = st.meshes[st.next];
    const std::size_t level = levels.size();
    const MeshData& src = md.lods[level];
    const fuhgl::math::Vec4* sphere = level < md.spheres.size() ? &md.spheres[level] : nullptr;
    const std::size_t slice = scheduler_->params().uploadSliceBytes;
    bool levelDone = false;
    if (slice > 0 && scheduler_->params().uploadBudgetMs > 0.f) {
        if (!st.cur) {
            st.cur.emplace();
            if (!st.cur->beginMeshData(src, sphere)) {
                st.cur.reset();
                levels.clear(); // skipped in attach()
                st.levelFailed = true;
            }
        }
        if (st.cur && st.cur->continueMeshData(src, slice)) {
            levels.push_back(std::move(*st.cur));
            st.cur.reset();
            levelDone = true;
        }
    } else {
        fuhgl::render::Mesh m;
        if (m.create()) {
            m.setMeshData(src, fuhgl::Buffer::Usage::StaticDraw, sphere);
            levels.push_back(std::move(m));
            levelDone = true;
        } else {
            levels.clear(); // skipped in attach()
            st.levelFailed = true;
        }
    }
    if (st.levelFailed || (levelDone && levels.size() >= md.lods.size())) {
        st.levelFailed = false;
        st.cur.reset();
        ++st.next;
    }
    return st.next < st.data.meshes.size();
}

void WorldStreamer::upload(ChunkData&& data) {
    Staging st;
    st.data = std::move(data);
    while (uploadPiece(st)) {
    }
    attach(std::move(st.data), std::move(st.meshes));
}

void WorldStreamer::attach(ChunkData&& data, std::vector<std::vector<fuhgl::render::Mesh>>&& meshes) {
    Resident& r = resident_[data.coord]; // built in place: MeshEntry::lod points into r.lods
    const std::string name = "chunk_" + std::to_string(data.coord.x) + "_" + std::to_string(data.coord.z);
    r.node = &parent_.createChild(name);
    for (const ChunkMeshData& md : data.meshes) r.expectedMeshes += md.lods.empty() ? 0u : 1u;
    for (std::size_t i = 0; i < data.meshes.size() && i < meshes.size(); ++i) {
        const ChunkMeshData& md = data.meshes[i];
        if (meshes[i].empty() || meshes[i].size() != md.lods.size()) continue;
        r.lods.emplace_back();
        fuhgl::render::LodMesh& lod = r.lods.back();
        if (!lod.create(std::move(meshes[i]), md.distances)) { r.lods.pop_back(); continue; }
        KindGroup& g = r.groups[static_cast<std::size_t>(md.kind)];
        if (!g.node) {
            g.node = &r.node->createChild(chunkMeshKindName(md.kind));
            g.mc = &g.node->attach<scene::MeshComponent>();
        }
        scene::MeshEntry& e = g.mc->addLodMesh(lod);
        if (md.kind == ChunkMeshKind::Clutter) e.castShadow = false;
        if (sim_ && md.kind == ChunkMeshKind::Terrain) e.simTint = true; // 12e: live drought/burn tint
        if (setup_) setup_(e, md.kind, md.building, md.city, md.cityBuilding);
        ++r.meshCount;
    }
    // C3c: vegetation instances join their prototype batches (re-synced at the end of update)
    r.instances = data.instances;
    for (const ChunkInstances& ci : r.instances) protos_[ci.prototype].dirty = true;
    // C3: report the geometry, keep the CPU data for the region cache
    r.gpuBytes = data.byteSize();
    r.tracked = gpu::trackBytes(registry_ ? *registry_ : gpu::GpuResourceRegistry::shared(), "FGG.world." + name,
                                gpu::ResourceCategory::Geometry, r.gpuBytes, gpu::ResourceKind::Buffer);
    stats_.residentGpuBytes += r.gpuBytes;
    ++stats_.chunksUploaded;
    if (scheduler_->params().cacheBytes > 0) r.cpu = std::move(data);
}

void WorldStreamer::unload(ChunkCoord c) {
    auto it = resident_.find(c);
    if (it == resident_.end()) return;
    stats_.residentGpuBytes -= std::min(stats_.residentGpuBytes, it->second.gpuBytes);
    for (const ChunkInstances& ci : it->second.instances) protos_[ci.prototype].dirty = true;
    parent_.removeChild(it->second.node); // drops the MeshEntries first, then the GL meshes
    if (!it->second.cpu.meshes.empty()) cachePut(std::move(it->second.cpu));
    resident_.erase(it);
}

void WorldStreamer::cachePut(ChunkData&& data) {
    const std::size_t budget = scheduler_->params().cacheBytes;
    if (budget == 0) return;
    const ChunkCoord c = data.coord;
    const std::size_t bytes = data.byteSize();
    if (bytes > budget) return;
    ChunkData previous;
    cacheTake(c, previous); // replace an older entry of the same chunk
    stats_.cacheBytes += bytes;
    cache_[c] = std::move(data);
    cacheOrder_.push_back(c);
    while (stats_.cacheBytes > budget && !cacheOrder_.empty()) { // evict least recently used
        const ChunkCoord victim = cacheOrder_.front();
        cacheOrder_.pop_front();
        auto vit = cache_.find(victim);
        if (vit == cache_.end()) continue;
        stats_.cacheBytes -= std::min(stats_.cacheBytes, vit->second.byteSize());
        cache_.erase(vit);
        ++stats_.cacheEvictions;
    }
}

bool WorldStreamer::cacheTake(ChunkCoord c, ChunkData& out) {
    auto it = cache_.find(c);
    if (it == cache_.end()) return false;
    stats_.cacheBytes -= std::min(stats_.cacheBytes, it->second.byteSize());
    out = std::move(it->second);
    cache_.erase(it);
    cacheOrder_.erase(std::remove(cacheOrder_.begin(), cacheOrder_.end(), c), cacheOrder_.end());
    return true;
}

void WorldStreamer::updateVisibility(const Vec3& camPos) {
    const StreamParams& p = scheduler_->params();
    for (auto& kv : resident_) {
        const float d = chunkDistance(world_, p.chunksPerSide, kv.first, camPos);
        for (int k = 0; k < kChunkMeshKindCount; ++k) {
            KindGroup& g = kv.second.groups[static_cast<std::size_t>(k)];
            if (!g.mc) continue;
            const float f = p.drawDistance[static_cast<std::size_t>(k)];
            const bool want = f <= 0.f || d <= f * p.loadRadius;
            if (want == g.visible) continue;
            std::swap(g.mc->meshes, g.hidden); // park / restore the entries (LodMesh stays alive)
            g.visible = want;
        }
    }
}

void WorldStreamer::update(const Vec3& camPos) {
    const StreamParams& p = scheduler_->params();
    lastUploads_ = lastUnloads_ = 0;
    scheduler_->setFocus(camPos);

    // 1) unload / cancel what moved out of the hysteresis radius
    std::vector<ChunkCoord> drop;
    for (const auto& kv : resident_)
        if (chunkDistance(world_, p.chunksPerSide, kv.first, camPos) > p.unloadRadius) drop.push_back(kv.first);
    for (ChunkCoord c : drop) { unload(c); ++lastUnloads_; }
    // C3: chunks still being uploaded that moved out: back to the cache (no GL objects yet)
    for (auto it = staging_.begin(); it != staging_.end();) {
        if (chunkDistance(world_, p.chunksPerSide, it->data.coord, camPos) > p.unloadRadius) {
            cachePut(std::move(it->data));
            it = staging_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = requested_.begin(); it != requested_.end();) {
        if (chunkDistance(world_, p.chunksPerSide, *it, camPos) > p.unloadRadius) {
            scheduler_->cancel(*it);
            it = requested_.erase(it);
        } else {
            ++it;
        }
    }
    // 2) request missing chunks, nearest first
    for (ChunkCoord c : chunksInRadius(world_, p.chunksPerSide, camPos, p.loadRadius))
        if (!resident_.count(c) && !requested_.count(c)) {
            bool staged = false;
            for (const Staging& st : staging_) staged = staged || st.data.coord == c;
            if (staged) continue;
            ChunkData cached;
            if (cacheTake(c, cached)) { // C3: region cache hit — no rebuild
                ++stats_.cacheHits;
                Staging st;
                st.data = std::move(cached);
                staging_.push_back(std::move(st));
                continue;
            }
            scheduler_->request(c);
            requested_.insert(c);
        }
    // 3) upload within the per-frame budget
    const auto t0 = std::chrono::steady_clock::now();
    auto elapsedMs = [&]() {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    };
    auto taken = [&](ChunkData& d) {
        requested_.erase(d.coord);
        ++stats_.chunksBuilt;
        stats_.buildMsTotal += d.buildMs;
        return !resident_.count(d.coord);
    };
    if (p.uploadBudgetMs <= 0.f) {
        // whole chunks, count-limited (G42 behaviour); restored cache entries first
        int budget = p.uploadsPerFrame;
        while (budget > 0 && !staging_.empty()) {
            upload(std::move(staging_.front().data));
            staging_.pop_front();
            ++lastUploads_;
            --budget;
        }
        for (ChunkData& d : scheduler_->takeFinished(static_cast<std::size_t>(std::max(budget, 0)))) {
            if (!taken(d)) continue;
            upload(std::move(d));
            ++lastUploads_;
        }
    } else {
        // C3: time-sliced — finished chunks queue up, meshes are uploaded until the budget is spent
        for (ChunkData& d : scheduler_->takeFinished(static_cast<std::size_t>(std::max(p.uploadsPerFrame, 1)))) {
            if (!taken(d)) continue;
            Staging st;
            st.data = std::move(d);
            staging_.push_back(std::move(st));
        }
        bool first = true;
        while (!staging_.empty() && (first || elapsedMs() < p.uploadBudgetMs)) {
            first = false;
            Staging& st = staging_.front();
            if (!uploadPiece(st)) {
                attach(std::move(st.data), std::move(st.meshes));
                staging_.pop_front();
                ++lastUploads_;
            }
        }
    }
    stats_.lastUploadMs = elapsedMs();
    stats_.maxUploadMs = std::max(stats_.maxUploadMs, stats_.lastUploadMs);

    // 4) per-kind draw distances
    updateVisibility(camPos);
    // 5) C3c: instanced vegetation batches follow the resident set
    syncInstanceBatches();
}

void WorldStreamer::syncInstanceBatches() {
    bool changed = false;
    const int interval = scheduler_->params().simVegetationInterval;
    const bool filterVegetation = sim_ && interval > 0;
    if (filterVegetation) {
        // 12e: the simulation advanced far enough -> every vegetation prototype is re-filtered
        const std::uint64_t epoch = sim_->stepCount() / static_cast<std::uint64_t>(interval);
        if (epoch != simEpoch_) {
            simEpoch_ = epoch;
            for (auto& kv : protos_)
                if (!isHouseProtoKey(kv.first) && kv.second.batch) kv.second.dirty = true;
            if (!protos_.empty()) ++stats_.vegetationRefilters;
        }
    }
    for (auto& kv : protos_) {
        Proto& pr = kv.second;
        if (!pr.dirty) continue;
        pr.dirty = false;
        changed = true;
        const int id = kv.first;
        std::vector<fuhgl::math::Mat4> all, charred;
        const bool houseProto = isHouseProtoKey(id);
        for (const auto& rkv : resident_)
            for (const ChunkInstances& ci : rkv.second.instances)
                if (ci.prototype == id) {
                    pr.kind = ci.kind;
                    if (filterVegetation && ci.ids.size() == ci.world.size()) {
                        // 12e: a placement survives or not depending on the simulation state at its cell
                        for (std::size_t k = 0; k < ci.world.size(); ++k)
                            if (sim_->survives(ci.world[k].m[12], ci.world[k].m[14], ci.ids[k]))
                                all.push_back(ci.world[k]);
                            else if (!houseProto && sim_->charAt(ci.world[k].m[12], ci.world[k].m[14]) > 0.35f)
                                charred.push_back(ci.world[k]); // burnt down: a charred remnant, not a hole
                    } else {
                        all.insert(all.end(), ci.world.begin(), ci.world.end());
                    }
                }
        if (!pr.batch && (!all.empty() || !charred.empty())) {
            // first use: the LOD chain comes from the prototype worker; until it is ready the
            // prototype stays dirty and is retried next update (no GL-thread stall)
            ChunkMeshData md;
            bool ready = false;
            {
                std::lock_guard<std::mutex> lk(protoMutex_);
                auto it = protoReady_.find(id);
                if (it != protoReady_.end()) {
                    md = std::move(it->second);
                    protoReady_.erase(it);
                    ready = true;
                } else if (!pr.requested) {
                    protoQueue_.push_back(id);
                    pr.requested = true;
                }
            }
            if (!ready) {
                protoCv_.notify_one();
                pr.dirty = true;
                continue;
            }
            std::vector<fuhgl::render::Mesh> levels;
            for (std::size_t li = 0; li < md.lods.size(); ++li) {
                fuhgl::render::Mesh m;
                if (!m.create()) break;
                m.setMeshData(md.lods[li], fuhgl::Buffer::Usage::StaticDraw,
                              li < md.spheres.size() ? &md.spheres[li] : nullptr);
                levels.push_back(std::move(m));
            }
            if (levels.size() != md.lods.size() || !pr.lod.create(std::move(levels), md.distances)) continue;
            const auto pit = protoPlacements_.find(id);
            pr.maxInstances = std::max(1, pit == protoPlacements_.end() ? 0 : pit->second);
            pr.batch = std::make_unique<render::InstanceBatch>();
            const bool ok = pr.lod.levelCount() > 1 ? pr.batch->create(pr.lod, pr.maxInstances)
                                                    : pr.batch->create(const_cast<fuhgl::render::Mesh&>(pr.lod.level(0)),
                                                                       pr.maxInstances);
            if (!ok) {
                pr.batch.reset();
                continue;
            }
            pr.batch->material = &vegMaterial_;
            pr.batch->castShadow = pr.kind != ChunkMeshKind::BuildingGlass; // like the batched trees/bushes (glass casts none)
            if (batchSetup_) batchSetup_(*pr.batch, pr.kind, id);
        }
        if (pr.batch) pr.batch->setTransforms(all.data(), static_cast<int>(all.size()));
        if (pr.batch && !charred.empty() && !pr.charBatch) {
            // first burn-down of this prototype: a second batch over the same LOD chain, dark material
            pr.charBatch = std::make_unique<render::InstanceBatch>();
            const bool ok = pr.lod.levelCount() > 1 ? pr.charBatch->create(pr.lod, pr.maxInstances)
                                                    : pr.charBatch->create(const_cast<fuhgl::render::Mesh&>(pr.lod.level(0)),
                                                                           pr.maxInstances);
            if (ok) {
                pr.charBatch->castShadow = pr.batch->castShadow;
                if (batchSetup_) batchSetup_(*pr.charBatch, pr.kind, id); // material id etc.
                pr.charBatch->material = &charMaterial_;                   // ...but always the charred look
            } else {
                pr.charBatch.reset();
            }
        }
        if (pr.charBatch) pr.charBatch->setTransforms(charred.data(), static_cast<int>(charred.size()));
    }
    if (!changed) return;
    batchList_.clear();
    std::uint32_t charredTotal = 0;
    for (auto& kv : protos_) {
        if (kv.second.batch && kv.second.batch->instanceCount() > 0) batchList_.push_back(kv.second.batch.get());
        if (kv.second.charBatch && kv.second.charBatch->instanceCount() > 0) {
            batchList_.push_back(kv.second.charBatch.get());
            charredTotal += static_cast<std::uint32_t>(kv.second.charBatch->instanceCount());
        }
    }
    stats_.charredInstances = charredTotal;
}

void WorldStreamer::preload(const Vec3& camPos) {
    const StreamParams& p = scheduler_->params();
    const std::size_t want = chunksInRadius(world_, p.chunksPerSide, camPos, p.loadRadius).size();
    for (int guard = 0; guard < 4096; ++guard) {
        update(camPos);
        std::size_t loaded = 0;
        for (ChunkCoord c : chunksInRadius(world_, p.chunksPerSide, camPos, p.loadRadius))
            if (resident_.count(c)) ++loaded;
        if (loaded >= want) break;
        if (lastUploads_ == 0 && staging_.empty()) scheduler_->waitIdle();
    }
    // C3c: and for the prototype LOD chains of the resident vegetation
    for (int guard = 0; guard < 100000; ++guard) {
        bool waiting = false;
        for (const auto& kv : protos_) waiting = waiting || (kv.second.dirty && !kv.second.batch);
        if (!waiting) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        syncInstanceBatches();
    }
}

} // namespace fuhglgraphics::world
