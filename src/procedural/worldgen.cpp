// World generator helper: generateWorld(params) builds either a landscape (G24 seeded noise
// heightmap with contrast shaping, island falloff, optional lake basin; scattered G37
// eco-driven vegetation trees + G26 bushes) or a city (G27 WFC layout
// from makeCityTiles() over a ground plate; street cells get a sidewalk underlay + dark asphalt
// slab, block cells a concrete lot + a procedural house (walls/door/windows + gabled roof as a
// separate mesh part), plaza cells a lawn + park bushes; optional G28 voronoi district plates).
// Pure CPU, deterministic per seed — the app attaches the result to a scene::Scene
// (Mesh::setMeshData + node transforms).

#include <fuhglgraphics/procedural/worldgen.hpp>
#include <fuhglgraphics/threading.hpp>
#include <fuhglgraphics/procedural/heightmap_import.hpp>
#include <fuhglgraphics/procedural/geo_features.hpp>
#include <fuhglgraphics/procedural/citygen.hpp>
#include <fuhglgraphics/procedural/footprint_building.hpp>
#include <fuhglgraphics/procedural/half_timbered.hpp>
#include <fuhglgraphics/procedural/landmarks.hpp>

#include <fuhglgraphics/procedural/plant.hpp>
#include <fuhglgraphics/procedural/vegetation.hpp>

#include <fuhgl/render.hpp>

#include <algorithm>
#include <array>
#include <thread>
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <cmath>
#include <cstdint>
#include <functional>
#include <cstdio>

#include <fuhglgraphics/math/deterministic.hpp>

namespace dmath = fuhglgraphics::math::dmath; // P3: libm-free transcendentals

namespace fuhglgraphics::procedural {

Biome biomeFromClimate(float temperature, float humidity) {
    // Whittaker lookup: x = humidity, y = temperature
    if (temperature < 0.25f) return humidity < 0.5f ? Biome::Tundra : Biome::Taiga;
    if (temperature < 0.55f) return humidity < 0.35f ? Biome::Grassland : Biome::Forest;
    return humidity < 0.4f ? Biome::Desert : Biome::Jungle;
}

namespace {

/// @brief Deterministic splitmix32 RNG (same stream on every platform).
struct Rng {
    std::uint32_t state;
    explicit Rng(std::uint32_t seed) : state(seed) {}
    std::uint32_t next() {
        state += 0x9E3779B9u;
        std::uint32_t z = state;
        z = (z ^ (z >> 16)) * 0x21F0AAADu;
        z = (z ^ (z >> 15)) * 0x735A2D97u;
        return z ^ (z >> 15);
    }
    /// @brief Uniform float in [0, 1).
    float nextf() { return static_cast<float>(next() * (1.0 / 4294967296.0)); }
};

float smoothstep(float e0, float e1, float x) {
    const float t = std::min(1.f, std::max(0.f, (x - e0) / (e1 - e0)));
    return t * t * (3.f - 2.f * t);
}

/// @brief Appends `src` transformed by `m` into `dst` (MeshData, 11 floats/vertex).
void appendTransformed(fuhgl::render::MeshData& dst, const fuhgl::render::MeshData& src,
                       const fuhgl::math::Mat4& m) {
    const fuhgl::math::Mat3 m3(m);
    const std::uint32_t base = static_cast<std::uint32_t>(dst.vertexCount());
    for (std::size_t i = 0; i < src.vertexCount(); ++i) {
        const float* v = &src.vertices[i * 11];
        const fuhgl::math::Vec4 p = m * fuhgl::math::Vec4{v[0], v[1], v[2], 1.f};
        const fuhgl::math::Vec3 n = fuhgl::math::normalize(m3 * fuhgl::math::Vec3{v[3], v[4], v[5]});
        dst.vertices.push_back(p.x); dst.vertices.push_back(p.y); dst.vertices.push_back(p.z);
        dst.vertices.push_back(n.x); dst.vertices.push_back(n.y); dst.vertices.push_back(n.z);
        for (int k = 6; k < 11; ++k) dst.vertices.push_back(v[k]);
    }
    for (const std::uint32_t idx : src.indices) dst.indices.push_back(base + idx);
}

/// @brief Appends `src` to `dst` (MeshData, 11 floats/vertex, indices offset) — used to merge
/// the G37 vegetation branch + leaf meshes into one PlacedMesh.
void appendMeshData(fuhgl::render::MeshData& dst, const fuhgl::render::MeshData& src) {
    const std::uint32_t base = static_cast<std::uint32_t>(dst.vertexCount());
    dst.vertices.insert(dst.vertices.end(), src.vertices.begin(), src.vertices.end());
    for (const std::uint32_t idx : src.indices) dst.indices.push_back(base + idx);
}

/// @brief Shifts every vertex of `md` by `dy` (boxData is centered at the origin).
void shiftY(fuhgl::render::MeshData& md, float dy) {
    for (std::size_t i = 0; i < md.vertexCount(); ++i) md.vertices[i * 11 + 1] += dy;
}

/// @brief UV sphere as MeshData (pos/normal/color/uv per vertex, outward CCW winding) —
/// used for the scattered rocks; keeps worldgen free of GL-side Mesh objects.
fuhgl::render::MeshData uvSphereData(float radius, int seg, const fuhgl::math::Vec3& color) {
    fuhgl::render::MeshData md;
    const int rings = std::max(3, seg);
    md.vertices.reserve(static_cast<std::size_t>(rings + 1) * (seg + 1) * 11);
    for (int r = 0; r <= rings; ++r) {
        const float phi = fuhgl::math::kPi * static_cast<float>(r) / rings; // 0..pi, top to bottom
        const float y = dmath::cos(phi) * radius;
        const float rr = dmath::sin(phi) * radius;
        for (int s = 0; s <= seg; ++s) {
            const float theta = 2.f * fuhgl::math::kPi * static_cast<float>(s) / seg;
            const float x = rr * dmath::cos(theta), z = rr * dmath::sin(theta);
            const fuhgl::math::Vec3 n = fuhgl::math::normalize({x, y, z});
            const float vert[11] = {x,  y,  z,  n.x, n.y, n.z, color.x, color.y, color.z,
                                    static_cast<float>(s) / seg, static_cast<float>(r) / rings};
            md.vertices.insert(md.vertices.end(), vert, vert + 11);
        }
    }
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < seg; ++s) {
            const std::uint32_t a = static_cast<std::uint32_t>(r * (seg + 1) + s);
            const std::uint32_t b = a + seg + 1;
            md.indices.push_back(a); md.indices.push_back(a + 1); md.indices.push_back(b);
            md.indices.push_back(a + 1); md.indices.push_back(b + 1); md.indices.push_back(b);
        }
    return md;
}

void pushVertex(fuhgl::render::MeshData& md, const fuhgl::math::Vec3& p, const fuhgl::math::Vec3& n,
                const fuhgl::math::Vec3& c, float u, float v) {
    md.vertices.push_back(p.x); md.vertices.push_back(p.y); md.vertices.push_back(p.z);
    md.vertices.push_back(n.x); md.vertices.push_back(n.y); md.vertices.push_back(n.z);
    md.vertices.push_back(c.x); md.vertices.push_back(c.y); md.vertices.push_back(c.z);
    md.vertices.push_back(u); md.vertices.push_back(v);
}

/// @brief One road slab: a flat quad at height `y` centered at (cx, cz) with per-corner edge
/// jitter (irregular street edges) and world-space uv (x,z)*uvScale so the app texture tiles.
void appendRoadSlab(fuhgl::render::MeshData& md, float cx, float cz, float half, float y,
                    const fuhgl::math::Vec3& col, float jitter, Rng& rng, float uvScale) {
    const float x0 = cx - half + (rng.nextf() - 0.5f) * 2.f * jitter;
    const float x1 = cx + half + (rng.nextf() - 0.5f) * 2.f * jitter;
    const float z0 = cz - half + (rng.nextf() - 0.5f) * 2.f * jitter;
    const float z1 = cz + half + (rng.nextf() - 0.5f) * 2.f * jitter;
    const fuhgl::math::Vec3 up{0.f, 1.f, 0.f};
    const std::uint32_t b = static_cast<std::uint32_t>(md.vertexCount());
    pushVertex(md, {x0, y, z0}, up, col, x0 * uvScale, z0 * uvScale);
    pushVertex(md, {x1, y, z0}, up, col, x1 * uvScale, z0 * uvScale);
    pushVertex(md, {x1, y, z1}, up, col, x1 * uvScale, z1 * uvScale);
    pushVertex(md, {x0, y, z1}, up, col, x0 * uvScale, z1 * uvScale);
    md.indices.push_back(b); md.indices.push_back(b + 2); md.indices.push_back(b + 1); // +y
    md.indices.push_back(b); md.indices.push_back(b + 3); md.indices.push_back(b + 2);
}

/// @brief Flat road quad over the axis-aligned rect [x0,x1]x[z0,z1] at height `y`, world-space
/// uv (no jitter) — the gate apron that extends a city street beyond the plate edge.
void appendRoadRect(fuhgl::render::MeshData& md, float x0, float z0, float x1, float z1, float y,
                    const fuhgl::math::Vec3& col, float uvScale) {
    const fuhgl::math::Vec3 up{0.f, 1.f, 0.f};
    const std::uint32_t b = static_cast<std::uint32_t>(md.vertexCount());
    pushVertex(md, {x0, y, z0}, up, col, x0 * uvScale, z0 * uvScale);
    pushVertex(md, {x1, y, z0}, up, col, x1 * uvScale, z0 * uvScale);
    pushVertex(md, {x1, y, z1}, up, col, x1 * uvScale, z1 * uvScale);
    pushVertex(md, {x0, y, z1}, up, col, x0 * uvScale, z1 * uvScale);
    md.indices.push_back(b); md.indices.push_back(b + 2); md.indices.push_back(b + 1); // +y
    md.indices.push_back(b); md.indices.push_back(b + 3); md.indices.push_back(b + 2);
}

/// @brief BFS labeling of the road components of a solved WFC grid: cells whose (rotated)
/// tile has an "r" edge are road cells; two road cells belong to the same component when they
/// share an "r" edge. Fills `compId` (per cell, -1 = no road) and returns the component sizes.
std::vector<std::size_t> labelRoadComponents(const std::vector<WfcCell>& cells,
                                             const std::vector<WfcTile>& tiles,
                                             int gridW, int gridH, std::vector<int>& compId) {
    static const int dx[4] = {1, 0, -1, 0}, dz[4] = {0, 1, 0, -1}; // E, S, W, N
    const std::size_t n = static_cast<std::size_t>(gridW) * gridH;
    compId.assign(n, -1);
    std::vector<char> isRoad(n, 0);
    for (int z = 0; z < gridH; ++z)
        for (int x = 0; x < gridW; ++x) {
            const WfcCell& c = cells[static_cast<std::size_t>(x) + gridW * z];
            if (c.tile < 0) continue;
            const auto tags = wfcRotatedTags(tiles[static_cast<std::size_t>(c.tile)], c.rot);
            for (const auto& tg : tags)
                if (tg == "r") isRoad[static_cast<std::size_t>(x) + gridW * z] = 1;
        }
    std::vector<std::size_t> sizes;
    for (std::size_t i = 0; i < n; ++i) {
        if (!isRoad[i] || compId[i] >= 0) continue;
        const int id = static_cast<int>(sizes.size());
        std::size_t count = 0;
        std::vector<int> stack{static_cast<int>(i)};
        compId[i] = id;
        while (!stack.empty()) {
            const int cur = stack.back();
            stack.pop_back();
            ++count;
            const int cx = cur % gridW, cz = cur / gridW;
            const WfcCell& c = cells[static_cast<std::size_t>(cur)];
            const auto tags = wfcRotatedTags(tiles[static_cast<std::size_t>(c.tile)], c.rot);
            for (int d = 0; d < 4; ++d) {
                if (tags[static_cast<std::size_t>(d)] != "r") continue;
                const int nx = cx + dx[d], nz = cz + dz[d];
                if (nx < 0 || nz < 0 || nx >= gridW || nz >= gridH) continue;
                const int ni = nx + gridW * nz;
                if (!isRoad[static_cast<std::size_t>(ni)] || compId[static_cast<std::size_t>(ni)] >= 0)
                    continue;
                // the neighbor must share the "r" tag on its opposite edge
                const WfcCell& nc = cells[static_cast<std::size_t>(ni)];
                const auto ntags = wfcRotatedTags(tiles[static_cast<std::size_t>(nc.tile)], nc.rot);
                if (ntags[static_cast<std::size_t>(kWfcOpposite[d])] != "r") continue;
                compId[static_cast<std::size_t>(ni)] = id;
                stack.push_back(ni);
            }
        }
        sizes.push_back(count);
    }
    return sizes;
}

/// @brief When `allowPathCuts` is false: converts every road cell outside the largest connected
/// road component into a "block" cell, so the street network is one uninterrupted component and
/// no path/park fragment can cut a street. Stays a valid WFC solution: all "r" edges of a
/// component are internal (a valid solve matches every "r" with an "r"), so relabeling a whole
/// component to "s" edges keeps every shared edge equal.
void repairRoadConnectivity(std::vector<WfcCell>& cells, const std::vector<WfcTile>& tiles,
                            int gridW, int gridH) {
    std::vector<int> compId;
    const auto sizes = labelRoadComponents(cells, tiles, gridW, gridH, compId);
    if (sizes.size() <= 1) return; // already one (or zero) component
    int largest = 0;
    for (std::size_t i = 1; i < sizes.size(); ++i)
        if (sizes[i] > sizes[largest]) largest = static_cast<int>(i);
    int blockTile = -1;
    for (std::size_t i = 0; i < tiles.size(); ++i)
        if (tiles[i].name == "block") blockTile = static_cast<int>(i);
    if (blockTile < 0) return;
    for (std::size_t i = 0; i < compId.size(); ++i)
        if (compId[i] >= 0 && compId[i] != largest) {
            cells[i].tile = blockTile;
            cells[i].rot = 0; // block is rotationally symmetric
        }
}

/// @brief Footprint that vegetation, rocks, clutter and road props keep off: a disc (house
/// pad) or an axis-aligned rect (city plate).
struct Blocker {
    fuhgl::math::Vec2 c{0.f, 0.f};
    float hx = 0.f, hz = 0.f; ///< rect half extents (rect, polygon bounds) / radius in hx (disc)
    bool isRect = false;
    /// optional polygon (geo footprint buildings): c/hx/hz are its bounding box
    std::shared_ptr<const std::vector<fuhgl::math::Vec2>> poly = nullptr;
    static Blocker disc(const fuhgl::math::Vec2& c, float r) { return {c, r, r, false, nullptr}; }
    static Blocker rect(const fuhgl::math::Vec2& c, float hx, float hz) { return {c, hx, hz, true, nullptr}; }
    static Blocker polygon(std::vector<fuhgl::math::Vec2> ring) {
        float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
        for (const auto& v : ring) {
            x0 = std::min(x0, v.x); x1 = std::max(x1, v.x);
            z0 = std::min(z0, v.y); z1 = std::max(z1, v.y);
        }
        return {{0.5f * (x0 + x1), 0.5f * (z0 + z1)}, 0.5f * (x1 - x0), 0.5f * (z1 - z0), true,
                std::make_shared<const std::vector<fuhgl::math::Vec2>>(std::move(ring))};
    }
    bool contains(float x, float z, float margin) const {
        if (isRect && !(std::fabs(x - c.x) <= hx + margin && std::fabs(z - c.y) <= hz + margin)) return false;
        if (poly) {
            const auto& r = *poly;
            bool in = false;
            for (std::size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) {
                const auto &a = r[i], &b = r[j];
                if ((a.y > z) != (b.y > z) && x < (b.x - a.x) * (z - a.y) / (b.y - a.y) + a.x) in = !in;
                if (margin > 0.f) { // within `margin` of an edge
                    const float ex = b.x - a.x, ez = b.y - a.y;
                    const float l2 = ex * ex + ez * ez;
                    const float t = l2 > 0.f ? std::min(1.f, std::max(0.f, ((x - a.x) * ex + (z - a.y) * ez) / l2)) : 0.f;
                    if (dmath::hypot(x - a.x - ex * t, z - a.y - ez * t) <= margin) return true;
                }
            }
            return in;
        }
        if (isRect) return true;
        return dmath::hypot(x - c.x, z - c.y) <= hx + margin;
    }
};

/// @brief Optional climate of the city site (Mode::World passes the world climate maps at the
/// city center; Mode::City derives a latitude/noise climate per block).
struct CityClimate {
    float temperature = 0.6f, humidity = 0.5f, precipitation = 0.5f;
    int biome = -1;
};
void solveCityLayout(const WorldGenParams& p, GeneratedWorld& w);
void buildCityMeshes(const WorldGenParams& p, GeneratedWorld& w, const CityClimate* climate,
                     const std::vector<int>& gateCells);

// --- landscape pipeline -------------------------------------------------------------------
// 1. macro relief: domain-warped coords + three spline/noise layers — continentalness mapped
//    through a Spline1D curve (ocean/coast/plains/mountains), an erosion map that blends smooth
//    fBm (meadows) with ridged multifractal (rugged), and a peaks&valleys ridged detail layer
// 2. hydraulic erosion (droplet particle sim, also produces the flow map) + thermal erosion,
//    optional terracing (quantized steps on high ground) + rivers (gradient descent from
//    mountain sources, V-carved channels, sinks filled to their spill point as ponds)
// 3. splatmap: R grass / G rock (slope) / B sand (shore + flow channels) / A snow (altitude),
//    plus climate maps (temperature/humidity) and a Whittaker biome lookup per cell
// 3c. settlements + G38 road network: terrain+climate pick the sites, A* least-cost paths
//     connect them (highway/country/trail hierarchy) and carve their bench into the terrain,
//     the road mask is merged into the splatmap, hamlet houses are placed off the corridor
// 4. vegetation & rocks scattered by poisson-disk sampling weighted by splatmap + biome,
//    suppressed on the road mask (weeds only at the frayed edges)

float cellWorld(const WorldGenParams& p, int g) { return p.worldSize / static_cast<float>(g - 1); }

/// @brief Hydraulic erosion: droplet particle simulation on the normalized heightmap.
/// Each droplet flows downhill, erodes sediment where fast/steep and deposits it in the flats;
/// the traveled water amount accumulates into `flow` (riverbeds).
void hydraulicErode(std::vector<float>& h, int g, int droplets, Rng& rng,
                    std::vector<float>& flow) {
    const std::size_t n = static_cast<std::size_t>(g) * g;
    flow.assign(n, 0.f);
    auto at = [&](int x, int z) { return h[static_cast<std::size_t>(x) + g * z]; };
    for (int d = 0; d < droplets; ++d) {
        float x = 1.f + rng.nextf() * (g - 3), z = 1.f + rng.nextf() * (g - 3);
        float speed = 1.f, water = 1.f, sediment = 0.f;
        for (int step = 0; step < 48; ++step) {
            const int xi = static_cast<int>(x), zi = static_cast<int>(z);
            // gradient via bilinear interpolation of the height differences
            const float fx = x - xi, fz = z - zi;
            const float h00 = at(xi, zi), h10 = at(xi + 1, zi), h01 = at(xi, zi + 1), h11 = at(xi + 1, zi + 1);
            const float gx = (h10 - h00) * (1.f - fz) + (h11 - h01) * fz;
            const float gz = (h01 - h00) * (1.f - fx) + (h11 - h10) * fx;
            float dirX = -gx, dirZ = -gz;
            const float len = std::sqrt(dirX * dirX + dirZ * dirZ);
            if (len < 1e-6f) break;
            dirX /= len;
            dirZ /= len;
            const float nx = x + dirX, nz = z + dirZ;
            // the bilinear stencil reads xi+1 / zi+1: stay strictly inside [0, g-1) (the old
            // "> g - 1" test let nx == g-1 through and read one cell past the row)
            if (nx < 0.f || nz < 0.f || nx >= g - 1.001f || nz >= g - 1.001f) break;
            const int nxi = static_cast<int>(nx), nzi = static_cast<int>(nz);
            const float nfx = nx - nxi, nfz = nz - nzi;
            const float newH = (at(nxi, nzi) * (1.f - nfx) + at(nxi + 1, nzi) * nfx) * (1.f - nfz) +
                               (at(nxi, nzi + 1) * (1.f - nfx) + at(nxi + 1, nzi + 1) * nfx) * nfz;
            const float oldH = h00 * (1.f - fx) * (1.f - fz) + h10 * fx * (1.f - fz) +
                               h01 * (1.f - fx) * fz + h11 * fx * fz;
            const float deltaH = oldH - newH; // >0: flowing downhill
            // erosion/deposition is distributed bilinearly over the 4 cells around the droplet
            // (a single-cell write digs pits + piles spikes that show up as needle artifacts)
            const std::size_t i00 = static_cast<std::size_t>(xi) + g * zi;
            auto spread = [&](float amount) {
                h[i00] += amount * (1.f - fx) * (1.f - fz);
                h[i00 + 1] += amount * fx * (1.f - fz);
                h[i00 + g] += amount * (1.f - fx) * fz;
                h[i00 + g + 1] += amount * fx * fz;
            };
            const float capacity = std::max(deltaH * speed * water * 4.f, 0.01f);
            if (deltaH <= 0.f) {
                // uphill step: fill the pit up to the next height at most (keeps the sediment
                // rest for later), instead of dumping the whole load into one cell
                const float deposit = std::min(sediment, -deltaH);
                spread(deposit);
                sediment -= deposit;
            } else if (sediment > capacity) {
                const float deposit = (sediment - capacity) * 0.5f;
                spread(deposit);
                sediment -= deposit;
            } else {
                const float amount = std::min((capacity - sediment) * 0.3f, deltaH * 0.5f);
                spread(-amount);
                sediment += amount;
            }
            speed = std::sqrt(std::max(0.f, speed * speed + deltaH * 4.f));
            water *= 0.985f;
            flow[i00] += water * speed * 0.02f;
            x = nx;
            z = nz;
            if (water < 0.01f) break;
        }
    }
    for (float& v : h) v = std::min(1.f, std::max(0.f, v));
    float maxFlow = 0.f;
    for (const float f : flow) maxFlow = std::max(maxFlow, f);
    if (maxFlow > 0.f)
        for (float& f : flow) f /= maxFlow;
}

/// @brief Thermal erosion: material slides down where the slope exceeds the talus threshold.
/// Double-buffered (Jacobi): every pass reads the heights of the previous pass and applies all
/// moves at once — the old in-place sweep carried material along the scan direction
/// (row-major bias: debris fans grew towards +x/+z only).
void thermalErode(std::vector<float>& h, int g, float talus, int passes) {
    std::vector<float> delta(h.size(), 0.f);
    const int off[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int pass = 0; pass < passes; ++pass) {
        std::fill(delta.begin(), delta.end(), 0.f);
        for (int z = 1; z < g - 1; ++z)
            for (int x = 1; x < g - 1; ++x) {
                const std::size_t c = static_cast<std::size_t>(x) + g * z;
                const float hc = h[c];
                for (const auto& o : off) {
                    const std::size_t ni = static_cast<std::size_t>(x + o[0]) + g * (z + o[1]);
                    const float diff = hc - h[ni];
                    if (diff > talus) {
                        const float move = (diff - talus) * 0.125f; // <= 4 outflows: stays stable
                        delta[c] -= move;
                        delta[ni] += move;
                    }
                }
            }
        for (std::size_t i = 0; i < h.size(); ++i) h[i] += delta[i];
    }
}

/// @brief Rivers: gradient descent from mountain source cells (h >= riverSourceMinH) down to
/// the water level. Each path cell carves a V-shaped channel (riverDepth at the center, fading
/// over riverWidth cells) into the heightmap and adds to the flow map. When the path gets stuck
/// in a sink above the water level, the connected basin is filled up to its spill point
/// (mountain lake, marked in `ponds`) and the river continues over the spill cell.
void carveRivers(std::vector<float>& h, int g, const WorldGenParams& p, Rng& rng,
                 std::vector<float>& flow, std::vector<unsigned char>& ponds) {
    ponds.assign(h.size(), 0);
    if (p.riverCount <= 0) return;
    auto at = [&](int x, int z) -> float& { return h[static_cast<std::size_t>(x) + g * z]; };
    // source candidates: high cells away from the border, highest first
    std::vector<std::pair<float, int>> cand;
    const int margin = std::max(2, g / 12);
    for (int a = 0; a < p.riverCount * 60 && static_cast<int>(cand.size()) < p.riverCount * 4; ++a) {
        const int x = margin + static_cast<int>(rng.nextf() * (g - 2 * margin));
        const int z = margin + static_cast<int>(rng.nextf() * (g - 2 * margin));
        const float hv = at(x, z);
        if (hv >= p.riverSourceMinH) cand.push_back({hv, x + g * z});
    }
    std::sort(cand.begin(), cand.end(), [](const std::pair<float, int>& a, const std::pair<float, int>& b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second; // phase 17: cell-index tie-break
    });
    const int rivers = std::min(p.riverCount, static_cast<int>(cand.size()));
    const float waterN = p.waterLevel;
    const float rw = std::max(0.6f, p.riverWidth);
    for (int r = 0; r < rivers; ++r) {
        int cx = cand[static_cast<std::size_t>(r)].second % g;
        int cz = cand[static_cast<std::size_t>(r)].second / g;
        std::vector<char> seen(h.size(), 0);
        for (int step = 0; step < g * 3; ++step) {
            // carve a V cross-section around the current cell
            const int cr = static_cast<int>(std::ceil(rw));
            for (int dz = -cr; dz <= cr; ++dz)
                for (int dx = -cr; dx <= cr; ++dx) {
                    const int x = cx + dx, z = cz + dz;
                    if (x < 1 || z < 1 || x >= g - 1 || z >= g - 1) continue;
                    const float d = std::sqrt(static_cast<float>(dx * dx + dz * dz));
                    if (d > rw) continue;
                    const float prof = 1.f - d / rw; // V profile across the channel
                    at(x, z) = std::max(0.f, at(x, z) - p.riverDepth * prof * prof);
                    // max-based accumulation: a cell counts as channel once, no matter how
                    // often the path loops over it (keeps the normalized flow map readable)
                    flow[static_cast<std::size_t>(x) + g * z] =
                        std::max(flow[static_cast<std::size_t>(x) + g * z], prof);
                }
            seen[static_cast<std::size_t>(cx) + g * cz] = 1;
            if (at(cx, cz) <= waterN + 0.001f) break; // reached the lake/sea
            // steepest descent over the 8 neighbors (tiny random jitter breaks ties/loops)
            int bx = cx, bz = cz;
            float bh = at(cx, cz) + rng.nextf() * 1e-4f;
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dz) continue;
                    const int x = cx + dx, z = cz + dz;
                    if (x < 1 || z < 1 || x >= g - 1 || z >= g - 1) continue;
                    const float hv = at(x, z) + rng.nextf() * 1e-4f;
                    if (hv < bh) { bh = hv; bx = x; bz = z; }
                }
            if (bx == cx && bz == cz) {
                // local sink above the water level: fill the basin to its spill point (pond)
                float spill = 1e9f;
                int sx = cx, sz = cz;
                for (int dz = -1; dz <= 1; ++dz)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int x = cx + dx, z = cz + dz;
                        if (x < 1 || z < 1 || x >= g - 1 || z >= g - 1) continue;
                        const float hv = at(x, z);
                        if (hv > at(cx, cz) && hv < spill) { spill = hv; sx = x; sz = z; }
                    }
                if (spill < 1e9f) {
                    const float level = spill - 0.002f;
                    std::vector<int> stack{cx + g * cz};
                    seen[static_cast<std::size_t>(cx) + g * cz] = 1;
                    while (!stack.empty()) {
                        const int cur = stack.back();
                        stack.pop_back();
                        const int ux = cur % g, uz = cur / g;
                        if (at(ux, uz) >= level) continue;
                        at(ux, uz) = level;
                        ponds[static_cast<std::size_t>(cur)] = 1;
                        for (int dz = -1; dz <= 1; ++dz)
                            for (int dx = -1; dx <= 1; ++dx) {
                                const int x = ux + dx, z = uz + dz;
                                if (x < 1 || z < 1 || x >= g - 1 || z >= g - 1) continue;
                                const std::size_t ni = static_cast<std::size_t>(x) + g * z;
                                if (!seen[ni] && at(x, z) < level) {
                                    seen[ni] = 1;
                                    stack.push_back(static_cast<int>(ni));
                                }
                            }
                    }
                    cx = sx;
                    cz = sz; // continue over the spill cell
                    continue;
                }
                break; // border sink: stop this river
            }
            if (seen[static_cast<std::size_t>(bx) + g * bz]) break; // loop guard
            cx = bx;
            cz = bz;
        }
    }
    // re-normalize the combined flow map
    float maxFlow = 0.f;
    for (const float f : flow) maxFlow = std::max(maxFlow, f);
    if (maxFlow > 0.f)
        for (float& f : flow) f /= maxFlow;
}

/// @brief Poisson-disk-ish scatter (dart throwing with a spatial hash): random points with a
/// guaranteed min distance, accepted with probability `weight(x,z)` (density mask).
std::vector<fuhgl::math::Vec2> poissonScatter(float half, float minDist, int maxPoints,
                                              const std::function<float(float, float)>& weight,
                                              Rng& rng) {
    std::vector<fuhgl::math::Vec2> pts;
    const float cell = minDist * 0.7071f;
    const int gw = std::max(1, static_cast<int>(std::ceil(2.f * half / cell)));
    std::vector<int> head(static_cast<std::size_t>(gw) * gw, -1);
    std::vector<int> next;
    const int attempts = maxPoints * 40;
    for (int a = 0; a < attempts && static_cast<int>(pts.size()) < maxPoints; ++a) {
        const float x = (rng.nextf() - 0.5f) * 2.f * half;
        const float z = (rng.nextf() - 0.5f) * 2.f * half;
        if (weight(x, z) < rng.nextf()) continue; // density-mask rejection
        const int cx = static_cast<int>((x + half) / cell), cz = static_cast<int>((z + half) / cell);
        bool tooClose = false;
        const int r = static_cast<int>(std::ceil(minDist / cell));
        for (int dz = -r; dz <= r && !tooClose; ++dz)
            for (int dx = -r; dx <= r && !tooClose; ++dx) {
                const int qx = cx + dx, qz = cz + dz;
                if (qx < 0 || qz < 0 || qx >= gw || qz >= gw) continue;
                for (int idx = head[static_cast<std::size_t>(qx) + gw * qz]; idx >= 0; idx = next[idx]) {
                    const float ddx = pts[idx].x - x, ddz = pts[idx].y - z;
                    if (ddx * ddx + ddz * ddz < minDist * minDist) { tooClose = true; break; }
                }
            }
        if (tooClose) continue;
        const int id = static_cast<int>(pts.size());
        pts.push_back({x, z});
        next.push_back(-1);
        const std::size_t cellIdx = static_cast<std::size_t>(cx) + gw * cz;
        next[id] = head[cellIdx];
        head[cellIdx] = id;
    }
    return pts;
}

// Phase 11: stage bookkeeping — timing, cumulative hash (when a report is requested), hooks,
// stopAfter. stage() returns false when the pipeline must stop here.
// PI-5: cumulative share of the total generation time after each stage (preset world, bench_worldgen:
// terrain 5 %, hydrology 1 %, climate 1 %, settlements 36 %, vegetation 53 %, life 4 %). Rounded.
float progressAfter(WorldStage s) {
    switch (s) {
        case WorldStage::Terrain: return 0.05f;
        case WorldStage::Hydrology: return 0.06f;
        case WorldStage::Climate: return 0.07f;
        case WorldStage::Settlements: return 0.43f;
        case WorldStage::Vegetation: return 0.96f;
        case WorldStage::Life: case WorldStage::City: case WorldStage::Done: return 1.f;
    }
    return 1.f;
}

struct StageRunner {
    const WorldGenParams& p;
    GeneratedWorld& w;
    WorldGenReport* report = nullptr;
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    bool stage(WorldStage s) {
        const auto now = std::chrono::steady_clock::now();
        for (const WorldStageHook& hook : p.stageHooks)
            if (hook) hook(s, w);
        if (report) {
            WorldStageRecord r;
            r.stage = s;
            r.ms = std::chrono::duration<double, std::milli>(now - t0).count();
            r.hash = worldHash(w).quantized; // after the hooks: what later stages will see
            report->stages.push_back(r);
            report->totalMs += r.ms;
        }
        t0 = std::chrono::steady_clock::now(); // hooks + hashing are not billed to the next stage
        if (p.progress) p.progress(s, progressAfter(s));
        if (p.stopAfter == s) return false;
        if (p.cancel && p.cancel->load(std::memory_order_relaxed) && s != WorldStage::Life && s != WorldStage::City) {
            w.cancelled = true;
            if (report) report->cancelled = true;
            return false;
        }
        return true;
    }
};

void generateLandscape(const WorldGenParams& p, GeneratedWorld& w, StageRunner& stages,
                       const ImportedTerrainFit* importFit = nullptr) {
    const std::vector<float>* imported = importFit ? &importFit->normalized : nullptr;
    Noise noise(p.seed);
    const int g = std::max(2, p.terrainGrid);
    w.gridW = g;
    w.gridH = g;
    w.sizeX = p.worldSize;
    w.sizeZ = p.worldSize;
    w.heightScale = p.terrainHeight;
    w.roadSurface = p.roadSurface;
    w.wetRoads = p.wetRoads;
    w.era = p.era;
    w.waterLevelWorld = p.waterLevel > 0.f ? p.waterLevel * p.terrainHeight : 0.f;
    w.heightmap.resize(static_cast<std::size_t>(g) * g);
    const float expo = std::max(0.05f, p.heightExponent);
    const float waterN = p.waterLevel; // normalized water level for masks
    // continentalness spline (Minecraft-style): deep ocean < contOcean, coast band up to
    // contCoast, plains up to contPlains, above that the curve rises steeply to mountains
    // With a water level the knots are placed RELATIVE to it: ocean floor below, the coast
    // band just above the water line, plains a third of the way up — otherwise (fixed knots
    // 0 / 0.03 / 0.38) the whole coast + most plains end up below waterLevel and the world
    // turns into an archipelago (~70 % water at waterLevel 0.3).
    if (imported && imported->size() == w.heightmap.size()) {
        // geo import: the measured relief replaces the noise layers (no edge falloff, no basin)
        w.heightmap = *imported;
    } else {
    Spline1D contSpline;
    const float wl = std::min(0.9f, std::max(0.f, p.waterLevel));
    if (wl > 0.f)
        contSpline.pts = {{p.contOcean - 0.25f, wl * 0.35f}, {p.contOcean, wl * 0.75f},
                          {p.contCoast, wl * 1.04f}, {p.contPlains, wl + (1.f - wl) * 0.32f},
                          {1.0f, 1.0f}};
    else
        contSpline.pts = {{p.contOcean - 0.25f, 0.f}, {p.contOcean, 0.f}, {p.contCoast, 0.03f},
                          {p.contPlains, 0.38f}, {1.0f, 1.0f}};
    for (int j = 0; j < g; ++j)
        for (int i = 0; i < g; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(g - 1);
            const float v = static_cast<float>(j) / static_cast<float>(g - 1);
            const float x = (u - 0.5f) * p.worldSize, z = (v - 0.5f) * p.worldSize;
            // 1. domain warp: distort the noise input -> flowing folds, organic coastlines
            float nx = x * p.noiseScale, nz = z * p.noiseScale;
            if (p.warpStrength > 0.f) {
                const fuhgl::math::Vec2 wp = noise.warp2(nx, nz, p.warpStrength, 3);
                nx = wp.x;
                nz = wp.y;
            }
            // 1a. continentalness layer mapped through the spline curve
            const float cont = noise.simplex2(nx * 0.22f + 7.3f, nz * 0.22f + 2.9f); // ~[-1,1]
            const float cu = std::min(1.f, std::max(0.f, cont * 0.5f + 0.5f));
            const float base = contSpline.eval(cu);
            // 1b. erosion map: high value = smooth (meadows, lake flats), low = rugged ridges
            const float ero =
                noise.fbm2(x * p.erosionScale + 31.7f, z * p.erosionScale + 11.2f, 3,
                           Noise::Base::Simplex) * 0.5f + 0.5f;
            const float plains = noise.fbm2(nx, nz, 5, Noise::Base::Simplex) * 0.5f + 0.5f;
            const float ridge = noise.ridged2(nx, nz, p.octaves, Noise::Base::Simplex); // sharp crests
            const float detail = plains * ero + ridge * (1.f - ero);
            // 1c. peaks & valleys: higher-frequency ridged detail scaled by the continental
            //     base, so oceans stay flat next to dramatic ridges
            const float pv =
                noise.ridged2(x * p.pvScale + 3.1f, z * p.pvScale + 8.7f, 4, Noise::Base::Simplex);
            // relief modulation acts on the height ABOVE the water line, so it shapes hills
            // without dragging the spline's coastline under water
            const float relief = 0.55f + 0.45f * detail;
            float h = wl > 0.f ? (base > wl ? wl + (base - wl) * relief : base)
                               : base * relief;
            h += pv * p.pvWeight * std::max(0.f, base - wl * 0.9f);
            h = dmath::pow(std::min(1.f, std::max(0.f, h)), expo);
            if (p.lakeRadius > 0.f) { // explicit round lake basin around the center
                const float d = dmath::hypot(x, z);
                h *= smoothstep(p.lakeRadius * 0.55f, p.lakeRadius, d);
            }
            const float edge = std::max(std::fabs(u - 0.5f), std::fabs(v - 0.5f)) * 2.f;
            const float fall = 1.f - smoothstep(0.82f, 1.f, edge);
            if (p.waterLevel > 0.f)
                h = h * fall + p.waterLevel * 1.05f * (1.f - fall); // shore ring above water
            else
                h *= fall;
            if (p.waterLevel > 0.f && h < p.waterLevel) h *= p.lakeCarve; // lake bed
            w.heightmap[static_cast<std::size_t>(i) + g * j] = h;
        }
    }

    if (!stages.stage(WorldStage::Terrain)) return;

    // 2. erosion: hydraulic droplets carve valleys/riverbeds (and fill the flow map),
    //    thermal passes relax slopes above the talus angle into debris fans
    Rng rng(p.seed ^ 0x7EE5u);
    if (p.erosionDroplets > 0)
        hydraulicErode(w.heightmap, g, p.erosionDroplets, rng, w.flowmap);
    else
        w.flowmap.assign(w.heightmap.size(), 0.f);
    if (p.thermalPasses > 0) thermalErode(w.heightmap, g, p.talus, p.thermalPasses);

    // 2b. terracing: quantize high terrain into steps (mesa / canyon / rice-terrace look),
    //     blended by terraceStrength on high ground only
    if (p.terraceSteps > 0) {
        const float steps = static_cast<float>(p.terraceSteps);
        const float strength = std::min(1.f, p.terraceStrength);
        for (float& hv : w.heightmap) {
            const float q = std::floor(hv * steps + 0.5f) / steps;
            const float t = smoothstep(0.5f, 0.85f, hv) * strength;
            hv = hv * (1.f - t) + q * t;
        }
    }

    // 2c. rivers: gradient descent from mountain sources carves V channels into the heightmap
    //     and the flow map; sinks above the water level become filled ponds (mountain lakes)
    carveRivers(w.heightmap, g, p, rng, w.flowmap, w.pondMask);
    // geo import step 2: OSM lakes + rivers (flat lake surfaces, traced/carved river beds)
    if (importFit && p.geoFeatures && p.importedTerrain && (p.geoRivers || p.geoLakes)) {
        GeoFeatures water;
        if (p.geoRivers) water.rivers = p.geoFeatures->rivers;
        if (p.geoLakes) water.lakes = p.geoFeatures->lakes;
        if (p.geoRoads) water.roads = p.geoFeatures->roads; // quays and room below bridges
        applyGeoWater(water, *p.importedTerrain, importFit->unitsPerMeter, w);
    }
    if (importFit && p.geoFeatures && p.importedTerrain && p.geoLanduse && !p.geoFeatures->landuse.empty())
        applyGeoLanduse(*p.geoFeatures, *p.importedTerrain, w);
    const bool geoLand = w.landuse.size() == static_cast<std::size_t>(g) * g;
    if (!stages.stage(WorldStage::Hydrology)) return;

    // 3. splatmap: per-cell material weights from height, slope and the erosion flow map.
    // Slope is measured in world units (dh_world/dx); the rock band is relative to the
    // steepest slope present so cliffs always get rock at any heightScale/grid combination.
    const float cell = cellWorld(p, g);
    std::vector<float> slopeMap;
    float rockHi = 0.f;
    // splatmap + climate/biome maps from the current heightmap — a lambda because Mode::World
    // re-runs it after leveling the settlement pads (slope/altitude changed there)
    auto computeSurfaceMaps = [&]() {
    w.splatmap.resize(static_cast<std::size_t>(g) * g * 4);
    auto hAt = [&](int x, int z) {
        x = std::min(g - 1, std::max(0, x));
        z = std::min(g - 1, std::max(0, z));
        return w.heightmap[static_cast<std::size_t>(x) + g * z];
    };
    slopeMap.assign(static_cast<std::size_t>(g) * g, 0.f);
    float maxSlope = 0.f;
    for (int j = 0; j < g; ++j)
        for (int i = 0; i < g; ++i) {
            const float gx = (hAt(i + 1, j) - hAt(i - 1, j)) * 0.5f * w.heightScale / cell;
            const float gz = (hAt(i, j + 1) - hAt(i, j - 1)) * 0.5f * w.heightScale / cell;
            const float slope = std::sqrt(gx * gx + gz * gz);
            slopeMap[static_cast<std::size_t>(i) + g * j] = slope;
            maxSlope = std::max(maxSlope, slope);
        }
    // the rock band is relative to the 99.5th slope percentile, not the single steepest cell:
    // one extreme outlier (a carved road bench, a quay embankment) must not wash out the rock
    // of every real cliff
    {
        std::vector<float> sorted(slopeMap);
        const std::size_t k = std::min(sorted.size() - 1, static_cast<std::size_t>(sorted.size() * 0.995));
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(k), sorted.end());
        maxSlope = std::max(1e-4f, std::min(maxSlope, sorted[k]));
    }
    const float rockLo = maxSlope * 0.5f;
    rockHi = maxSlope * 0.95f;
    // snowline relative to the land above the water level (only the upper ~40 % of the land
    // relief carries snow; at waterLevel 0 this is the classic 0.58..0.8 band)
    float snowLo = 0.58f + 0.42f * std::min(0.9f, std::max(0.f, waterN)) * 0.5f;
    float snowHi = std::min(0.97f, snowLo + 0.22f);
    if (importFit) { // imported terrain: snowline at a real altitude (meters)
        const float range = std::max(1e-3f, importFit->maxMeters - importFit->minMeters);
        snowLo = (p.importedSnowlineMeters - importFit->minMeters) / range;
        snowHi = (p.importedSnowlineMeters + 400.f - importFit->minMeters) / range;
    }
    const bool geoWater = w.waterMask.size() == static_cast<std::size_t>(g) * g;
    for (int j = 0; j < g; ++j)
        for (int i = 0; i < g; ++i) {
            const float h = hAt(i, j);
            const float slope = slopeMap[static_cast<std::size_t>(i) + g * j];
            const float flow = w.flowmap[static_cast<std::size_t>(i) + g * j];
            float rock = smoothstep(rockLo, rockHi, slope);
            float snow = smoothstep(snowLo, snowHi, h); // altitude-based snowline (heightmap is [0,1])
            // shore band + riverbeds; flow enters squared so only real channels turn sandy
            // (the normalized droplet flow is > 0 almost everywhere)
            // (imported terrain without water: no shore band along the lowest ground)
            float sand = (importFit && waterN <= 0.f ? 0.f : smoothstep(0.035f, 0.f, std::fabs(h - waterN))) +
                         flow * flow * 0.6f;
            sand = std::min(1.f, sand);
            float grass = std::min(1.f, std::max(0.f, 1.f - rock - snow - sand));
            if (h < waterN) grass *= 0.15f; // lake bed
            if (geoLand) { // OSM land use: ground cover
                switch (static_cast<GeoLanduse>(w.landuse[static_cast<std::size_t>(i) + g * j])) {
                case GeoLanduse::Rock: rock = std::max(rock, 0.9f); grass *= 0.1f; break;
                case GeoLanduse::Glacier: snow = 1.f; grass = 0.f; break;
                case GeoLanduse::Built:
                    if (p.era == Era::Medieval) break; // gardens and meadows between the houses, no sealed yards
                    rock = std::max(rock, 0.25f); grass *= 0.55f; break;
                case GeoLanduse::Farmland: sand = std::max(sand, 0.25f); break;
                case GeoLanduse::Wetland: sand = std::max(sand, 0.3f); break;
                default: break;
                }
            }
            if (geoWater && w.waterMask[static_cast<std::size_t>(i) + g * j]) { // OSM river / lake bed
                grass = 0.f;
                sand = 1.f;
            }
            const std::size_t idx = (static_cast<std::size_t>(i) + g * j) * 4;
            w.splatmap[idx + 0] = static_cast<unsigned char>(grass * 255.f);
            w.splatmap[idx + 1] = static_cast<unsigned char>(std::min(1.f, rock) * 255.f);
            w.splatmap[idx + 2] = static_cast<unsigned char>(sand * 255.f);
            w.splatmap[idx + 3] = static_cast<unsigned char>(snow * 255.f);
        }

    // 3b. climate maps + Whittaker biome lookup. The continuous temperature/humidity fields
    //     are what an app blends biome colors with (soft borders, no hard edges); the biome id
    //     per cell is for introspection + scatter species.
    if (p.climateMaps) {
        const std::size_t n = static_cast<std::size_t>(g) * g;
        w.temperature.assign(n, 0.f);
        w.humidity.assign(n, 0.f);
        w.biome.assign(n, 0);
        for (int j = 0; j < g; ++j)
            for (int i = 0; i < g; ++i) {
                const float x = (static_cast<float>(i) / (g - 1) - 0.5f) * p.worldSize;
                const float z = (static_cast<float>(j) / (g - 1) - 0.5f) * p.worldSize;
                const std::size_t idx = static_cast<std::size_t>(i) + g * j;
                const float h = w.heightmap[idx];
                // temperature: latitude (equator at the map center) + variation noise - altitude
                const float lat = std::fabs(z) / (p.worldSize * 0.5f);
                float temp = 1.f - lat * 0.85f +
                             noise.fbm2(x * p.tempNoiseScale + 51.3f, z * p.tempNoiseScale + 17.9f, 3,
                                        Noise::Base::Simplex) * 0.3f -
                             h * p.lapseRate;
                temp = std::min(1.f, std::max(0.f, temp));
                // humidity: noise + boost near water + boost along rivers (flow map)
                float hum = noise.fbm2(x * p.humidityNoiseScale + 7.9f, z * p.humidityNoiseScale + 3.1f, 4,
                                       Noise::Base::Simplex) * 0.5f + 0.5f;
                if (h < waterN + 0.03f) hum += 0.35f;
                hum += w.flowmap[idx] * p.humidityRiverBoost;
                hum = std::min(1.f, std::max(0.f, hum));
                w.temperature[idx] = temp;
                w.humidity[idx] = hum;
                // Whittaker lookup: x = humidity, y = temperature
                Biome b;
                if (h < waterN) b = Biome::Ocean;
                else if (std::fabs(h - waterN) < 0.035f) b = Biome::Shore;
                else b = biomeFromClimate(temp, hum);
                // overrides: steep slopes = rock, high altitude = snow
                if (slopeMap[idx] > rockHi) b = Biome::Rock;
                else if (h > snowHi) b = Biome::Snow;
                if (geoLand) { // OSM land use overrides the climate lookup
                    switch (static_cast<GeoLanduse>(w.landuse[idx])) {
                    case GeoLanduse::Forest:
                        if (b != Biome::Taiga && b != Biome::Jungle && b != Biome::Snow) b = Biome::Forest;
                        break;
                    case GeoLanduse::Meadow:
                    case GeoLanduse::Farmland:
                    case GeoLanduse::Built: b = Biome::Grassland; break;
                    case GeoLanduse::Rock: b = Biome::Rock; break;
                    case GeoLanduse::Glacier: b = Biome::Snow; break;
                    default: break;
                    }
                }
                if (geoWater && w.waterMask[idx]) b = Biome::Ocean; // OSM river / lake: open water
                w.biome[idx] = static_cast<unsigned char>(b);
            }
    } else {
        w.temperature.clear();
        w.humidity.clear();
        w.biome.clear();
    }
    }; // computeSurfaceMaps
    computeSurfaceMaps();
    if (!stages.stage(WorldStage::Climate)) return;

    // 3c. settlements + G38 organic road network — the closed world loop: terrain & climate
    //     pick the settlement sites (Mode::World: a hierarchy of WFC cities on leveled pads,
    //     villages and hamlets), the sites are connected by least-cost paths (A* with physics
    //     costs) whose bench is carved into the terrain, the road mask is merged into the
    //     splatmap, houses are placed road-facing on their own leveled pads, and the scatter
    //     below keeps vegetation off the roads and every footprint (weeds at the road edges)
    const bool worldMode = p.mode == WorldGenParams::Mode::World;
    const float half3 = p.worldSize * 0.5f;
    auto gridIdxAt = [&](float x, float z) {
        const float u = std::min(1.f, std::max(0.f, x / w.sizeX + 0.5f)) * (g - 1);
        const float v = std::min(1.f, std::max(0.f, z / w.sizeZ + 0.5f)) * (g - 1);
        return static_cast<std::size_t>(u) + g * static_cast<std::size_t>(v);
    };
    auto siteBiome = [&](float x, float z) -> int {
        return w.biome.empty() ? -1 : static_cast<int>(w.biome[gridIdxAt(x, z)]);
    };
    auto cellPos = [&](int i, int j) {
        return fuhgl::math::Vec2{(static_cast<float>(i) / (g - 1) - 0.5f) * p.worldSize,
                                 (static_cast<float>(j) / (g - 1) - 0.5f) * p.worldSize};
    };
    std::vector<Blocker> blockers; // footprints (city plates, houses) vegetation/clutter keep off
    struct SiteSpec {
        fuhgl::math::Vec2 center, hub;
        float radius = 8.f, importance = 0.5f;
        SettlementKind kind = SettlementKind::Hamlet;
        int city = -1;
    };
    std::vector<SiteSpec> specs;
    std::vector<float> keepOut; // A* keep-out (city plates) — empty when there is no city

    if (worldMode && g >= 16) {
        // --- distance-to-water field (grid steps, 8-neighbor chamfer) for "cities by the
        //     river/lake" suitability: lake cells and strong flow channels are water sources
        std::vector<float> waterDist(static_cast<std::size_t>(g) * g, 1e9f);
        {
            std::vector<int> queue;
            for (int j = 0; j < g; ++j)
                for (int i = 0; i < g; ++i) {
                    const std::size_t idx = static_cast<std::size_t>(i) + g * j;
                    if ((waterN > 0.f && w.heightmap[idx] < waterN) || w.flowmap[idx] > 0.55f) {
                        waterDist[idx] = 0.f;
                        queue.push_back(static_cast<int>(idx));
                    }
                }
            // two-pass chamfer distance transform (cheap, good enough for a suitability score)
            for (int pass = 0; pass < 2; ++pass)
                for (int jj = 0; jj < g; ++jj)
                    for (int ii = 0; ii < g; ++ii) {
                        const int i = pass == 0 ? ii : g - 1 - ii, j = pass == 0 ? jj : g - 1 - jj;
                        float& d = waterDist[static_cast<std::size_t>(i) + g * j];
                        const int s = pass == 0 ? -1 : 1;
                        const int nb[4][2] = {{s, 0}, {0, s}, {s, s}, {-s, s}};
                        for (const auto& o : nb) {
                            const int x = i + o[0], z = j + o[1];
                            if (x < 0 || z < 0 || x >= g || z >= g) continue;
                            const float c = (o[0] != 0 && o[1] != 0) ? 1.4142f : 1.f;
                            d = std::min(d, waterDist[static_cast<std::size_t>(x) + g * z] + c);
                        }
                    }
        }
        const float cellW = cellWorld(p, g);
        auto waterDistAt = [&](float x, float z) { return waterDist[gridIdxAt(x, z)] * cellW; };
        // statistics of the terrain over a square (half extent `hx`) or disc (radius `hx`)
        struct PadStats {
            float mean = 0.f, sd = 0.f, median = 0.f, landMedian = 0.f, waterFrac = 0.f, maxSlope = 0.f;
        };
        auto padStats = [&](float cx, float cz, float hx, bool square) {
            PadStats st;
            std::vector<float> hs;
            int water = 0, n = 0;
            for (int b = -6; b <= 6; ++b)
                for (int a = -6; a <= 6; ++a) {
                    const float ox = hx * a / 6.f, oz = hx * b / 6.f;
                    if (!square && ox * ox + oz * oz > hx * hx) continue;
                    const float y = w.heightAt(cx + ox, cz + oz);
                    hs.push_back(y);
                    st.maxSlope = std::max(st.maxSlope, slopeMap[gridIdxAt(cx + ox, cz + oz)]);
                    if (y < w.waterLevelWorld + 0.3f) ++water;
                    ++n;
                }
            double sum = 0, sum2 = 0;
            for (const float y : hs) { sum += y; sum2 += static_cast<double>(y) * y; }
            st.mean = static_cast<float>(sum / n);
            st.sd = static_cast<float>(std::sqrt(std::max(0.0, sum2 / n - (sum / n) * (sum / n))));
            std::nth_element(hs.begin(), hs.begin() + hs.size() / 2, hs.end());
            st.median = hs[hs.size() / 2];
            std::vector<float> land;
            for (const float y : hs)
                if (y >= w.waterLevelWorld + 0.3f) land.push_back(y);
            if (!land.empty()) {
                std::nth_element(land.begin(), land.begin() + land.size() / 2, land.end());
                st.landMedian = land[land.size() / 2];
            } else {
                st.landMedian = w.waterLevelWorld + 1.2f;
            }
            st.waterFrac = static_cast<float>(water) / n;
            return st;
        };
        auto badBiome = [&](float x, float z) {
            const int b = siteBiome(x, z);
            return b == static_cast<int>(Biome::Snow) || b == static_cast<int>(Biome::Rock);
        };
        auto farFromSpecs = [&](float x, float z, float r) {
            for (const auto& sp : specs)
                if (dmath::hypot(x - sp.center.x, z - sp.center.y) < r + sp.radius) return false;
            return true;
        };

        // --- cities: flat land near water, away from the border; leveled plateau + WFC grid
        const float cityHalf = std::max(2, p.cityGrid) * p.cellSize * 0.5f;
        const float cityReach = cityHalf + p.cityPadBlend + p.citySiteMargin;
        Rng cityRng(p.seed ^ 0xC1E5u);
        for (int ci = 0; ci < p.cityCount; ++ci) {
            const float lim = half3 - cityReach;
            if (lim <= 0.f) break;
            float bestScore = 1e9f;
            fuhgl::math::Vec2 best{0.f, 0.f};
            float bestPlateau = 0.f;
            const float stepC = std::max(cellW * 2.f, cityHalf * 0.25f);
            for (float cz = -lim; cz <= lim; cz += stepC)
                for (float cx = -lim; cx <= lim; cx += stepC) {
                    if (!farFromSpecs(cx, cz, cityHalf * 1.42f + 40.f)) continue;
                    if (badBiome(cx, cz)) continue;
                    const PadStats st = padStats(cx, cz, cityHalf * 1.05f, true);
                    // some water under the plate is fine (the plateau is raised as a quay /
                    // embankment), a city in the middle of the lake is not
                    if (st.waterFrac > 0.45f) continue;
                    const float wd = waterDistAt(cx, cz) - cityHalf; // distance plate edge -> water
                    float score = st.sd * 0.5f + st.waterFrac * 4.f +
                                  std::max(0.f, st.median - w.waterLevelWorld - 4.f) * 0.12f;
                    score += std::min(3.f, std::max(0.f, wd) / 18.f);          // by the river/lake
                    score += dmath::hypot(cx, cz) / half3 * 0.6f;                 // central-ish
                    if (siteBiome(cx, cz) == static_cast<int>(Biome::Desert)) score += 1.5f;
                    score += cityRng.nextf() * 0.05f;                           // seeded tie break
                    if (score < bestScore) {
                        bestScore = score;
                        best = {cx, cz};
                        bestPlateau = std::max(st.landMedian, w.waterLevelWorld + 1.2f);
                    }
                }
            if (bestScore >= 1e9f) break; // no space left for (another) city
            // level the plateau: square plate + soft blend ring (rounded-square distance)
            const float pn = bestPlateau / w.heightScale;
            for (int j = 0; j < g; ++j)
                for (int i = 0; i < g; ++i) {
                    const auto xz = cellPos(i, j);
                    const float dx = std::max(0.f, std::fabs(xz.x - best.x) - cityHalf);
                    const float dz = std::max(0.f, std::fabs(xz.y - best.y) - cityHalf);
                    const float t = 1.f - smoothstep(0.f, p.cityPadBlend, dmath::hypot(dx, dz));
                    if (t <= 0.f) continue;
                    float& hv = w.heightmap[static_cast<std::size_t>(i) + g * j];
                    hv = hv * (1.f - t) + pn * t;
                }
            // the city layout itself (WFC), with the climate of the site
            WorldGenParams cp = p;
            cp.mode = WorldGenParams::Mode::City;
            cp.seed = p.seed ^ (0xC17u + static_cast<unsigned>(ci) * 7919u);
            GeneratedWorld cw;
            cw.mode = WorldGenParams::Mode::City;
            cw.seed = cp.seed;
            solveCityLayout(cp, cw);
            PlacedCity pc;
            pc.origin = {best.x, bestPlateau, best.y};
            pc.halfExtent = cityHalf;
            pc.grid = cw.cityW;
            pc.cellSize = p.cellSize;
            specs.push_back({best, best, cityHalf * 1.4142f, 1.f, SettlementKind::City,
                             static_cast<int>(w.cities.size())});
            w.cities.push_back(std::move(pc));
            // keep the solved layout; meshes are built once the gate side is known
            w.cities.back().cells = std::move(cw.cells);
            w.cities.back().tiles = std::move(cw.tiles);
        }

        // --- villages: flat, dry land with water nearby, spaced from cities + each other
        const float vilR = 10.f + p.housesPerVillage * 1.5f;
        Rng vilRng(p.seed ^ 0x51A6u);
        for (int vi = 0; vi < p.villageCount; ++vi) {
            const float lim = half3 - vilR - 12.f;
            float bestScore = 1e9f;
            fuhgl::math::Vec2 best{0.f, 0.f};
            const float stepV = std::max(cellW * 2.f, vilR * 0.5f);
            // a seeded offset of the candidate lattice varies the layout per seed
            const float offX = (vilRng.nextf() - 0.5f) * stepV, offZ = (vilRng.nextf() - 0.5f) * stepV;
            for (float cz = -lim + offZ; cz <= lim; cz += stepV)
                for (float cx = -lim + offX; cx <= lim; cx += stepV) {
                    if (!farFromSpecs(cx, cz, vilR + 34.f)) continue;
                    if (badBiome(cx, cz)) continue;
                    // the village core must be dry; the outskirts may run down to the shore
                    // (houses skip wet spots themselves)
                    const PadStats st = padStats(cx, cz, vilR * 0.6f, false);
                    if (st.waterFrac > 0.15f) continue;
                    if (w.heightAt(cx, cz) < w.waterLevelWorld + 0.8f) continue;
                    const PadStats outer = padStats(cx, cz, vilR, false);
                    if (outer.waterFrac > 0.55f) continue;
                    float score = st.sd * 0.6f + st.maxSlope * 1.5f + outer.waterFrac * 2.f;
                    score += std::min(2.f, waterDistAt(cx, cz) / 30.f);
                    // spread: prefer sites far from the already placed ones (not clumped)
                    float nearest = 1e9f;
                    for (const auto& sp : specs)
                        nearest = std::min(nearest, dmath::hypot(cx - sp.center.x, cz - sp.center.y));
                    if (nearest < 1e8f) score += std::max(0.f, 1.f - nearest / (p.worldSize * 0.45f)) * 1.5f;
                    score += vilRng.nextf() * 0.4f;
                    if (score < bestScore) { bestScore = score; best = {cx, cz}; }
                }
            if (bestScore >= 1e9f) break;
            // soft leveling of the village ground (the "Dorfanger"): 70 % towards the mean
            const PadStats st = padStats(best.x, best.y, vilR, false);
            const float pn = std::max(st.mean, w.waterLevelWorld + 0.9f) / w.heightScale;
            for (int j = 0; j < g; ++j)
                for (int i = 0; i < g; ++i) {
                    const auto xz = cellPos(i, j);
                    const float d = dmath::hypot(xz.x - best.x, xz.y - best.y);
                    const float t = 0.7f * (1.f - smoothstep(vilR * 0.6f, vilR + 10.f, d));
                    if (t <= 0.f) continue;
                    float& hv = w.heightmap[static_cast<std::size_t>(i) + g * j];
                    if (hv < waterN) continue; // keep the shoreline
                    hv = hv * (1.f - t) + pn * t;
                }
            specs.push_back({best, best, vilR, 0.82f, SettlementKind::Village, -1});
        }

        // terrain changed under the pads: refresh slope/splat/climate before routing
        computeSurfaceMaps();

        // --- city gates: open the street grid towards the other settlements, build meshes
        for (std::size_t ci = 0; ci < w.cities.size(); ++ci) {
            PlacedCity& pc = w.cities[ci];
            const fuhgl::math::Vec2 cc{pc.origin.x, pc.origin.z};
            fuhgl::math::Vec2 target{0.f, 0.f};
            int nTarget = 0;
            for (const auto& sp : specs)
                if (sp.kind != SettlementKind::City) { target.x += sp.center.x; target.y += sp.center.y; ++nTarget; }
            if (nTarget > 0) { target.x /= nTarget; target.y /= nTarget; }
            else target = {-cc.x, -cc.y}; // towards the world center
            const float dx = target.x - cc.x, dz = target.y - cc.y;
            // gate side: towards the other settlements, but only where dry land continues
            // beyond the plate (a gate onto the lake would start the road on a bridge)
            int side = 0;
            {
                const int sdx[4] = {1, 0, -1, 0}, sdz[4] = {0, 1, 0, -1};
                const float tl = std::max(1e-3f, dmath::hypot(dx, dz));
                float bestS = 1e9f;
                for (int sd = 0; sd < 4; ++sd) {
                    int wet = 0, n = 0;
                    for (int k = 0; k < 12; ++k) {
                        const float out = pc.halfExtent + 4.f + k * 3.f;
                        for (int l = -2; l <= 2; ++l) {
                            const float lat = l * pc.halfExtent * 0.3f;
                            const float x = cc.x + sdx[sd] * out + (sdx[sd] == 0 ? lat : 0.f);
                            const float z = cc.y + sdz[sd] * out + (sdz[sd] == 0 ? lat : 0.f);
                            if (std::fabs(x) > half3 || std::fabs(z) > half3 ||
                                w.heightAt(x, z) < w.waterLevelWorld + 0.4f) ++wet;
                            ++n;
                        }
                    }
                    const float align = (sdx[sd] * dx + sdz[sd] * dz) / tl; // 1 = facing the target
                    const float score = (1.f - align) + static_cast<float>(wet) / n * 4.f;
                    if (score < bestS) { bestS = score; side = sd; }
                }
            }
            // preferred position along the side: projection of the target direction
            const float lat = (side == 0 || side == 2) ? dz : dx;
            const float len = std::max(1e-3f, dmath::hypot(dx, dz));
            const int along = std::min(pc.grid - 2, std::max(1, static_cast<int>(std::lround(
                (pc.grid - 1) * 0.5f + lat / len * (pc.grid - 1) * 0.5f))));
            int gate = openCityGate(pc.cells, pc.tiles, pc.grid, side, along);
            int gateSide = side;
            for (int alt = 1; gate < 0 && alt < 4; ++alt) { // fall back to the other sides
                gateSide = (side + alt) % 4;
                gate = openCityGate(pc.cells, pc.tiles, pc.grid, gateSide, pc.grid / 2);
            }
            WorldGenParams cp = p;
            cp.mode = WorldGenParams::Mode::City;
            cp.seed = p.seed ^ (0xC17u + static_cast<unsigned>(ci) * 7919u);
            GeneratedWorld cw;
            cw.cells = pc.cells;
            cw.tiles = pc.tiles;
            cw.cityW = pc.grid;
            cw.cityH = pc.grid;
            cw.cityCellSize = p.cellSize;
            cw.roadSurface = p.roadSurface;
            cw.wetRoads = p.wetRoads;
            CityClimate clim;
            const std::size_t cidx = gridIdxAt(cc.x, cc.y);
            if (!w.temperature.empty()) {
                clim.temperature = w.temperature[cidx];
                clim.humidity = w.humidity[cidx];
                clim.precipitation = std::min(1.f, w.humidity[cidx] * 0.95f);
                clim.biome = static_cast<int>(biomeFromClimate(clim.temperature, clim.humidity));
            }
            std::vector<int> gates;
            if (gate >= 0) gates.push_back(gate);
            buildCityMeshes(cp, cw, w.temperature.empty() ? nullptr : &clim, gates);
            pc.ground = std::move(cw.cityGround);
            pc.roads = std::move(cw.roads);
            pc.pavements = std::move(cw.pavements);
            pc.districts = std::move(cw.districts);
            {
                // C5: the city's prototypes join the world pool (indices shift by the pool size so far)
                const int base = static_cast<int>(w.housePrototypes.size());
                for (PlacedMesh& b : cw.buildings)
                    if (b.housePrototype >= 0) b.housePrototype += base;
                for (PlacedMesh& proto : cw.housePrototypes) w.housePrototypes.push_back(std::move(proto));
            }
            pc.buildings = std::move(cw.buildings);
            pc.bushes = std::move(cw.bushes);
            pc.landmarks = std::move(cw.landmarks);
            pc.walls = std::move(cw.cityWalls);
            pc.parkCellCount = cw.parkCellCount;
            pc.roadSurface = p.roadSurface;
            pc.wetRoads = p.wetRoads;
            pc.gateCells = gates;
            // road hub just outside the gate apron (the landscape road starts there)
            fuhgl::math::Vec2 hub = cc;
            if (gate >= 0) {
                const int gx = gate % pc.grid, gz = gate / pc.grid;
                const int ddx[4] = {1, 0, -1, 0}, ddz[4] = {0, 1, 0, -1};
                const float lx = (gx - (pc.grid - 1) * 0.5f) * p.cellSize;
                const float lz = (gz - (pc.grid - 1) * 0.5f) * p.cellSize;
                hub = {cc.x + lx + ddx[gateSide] * p.cellSize * 0.95f,
                       cc.y + lz + ddz[gateSide] * p.cellSize * 0.95f};
                pc.gates.push_back(hub);
            }
            for (auto& sp : specs)
                if (sp.city == static_cast<int>(ci)) sp.hub = hub;
            blockers.push_back(Blocker::rect(cc, cityHalf + 1.5f, cityHalf + 1.5f));
        }
        if (!w.cities.empty()) {
            keepOut.assign(static_cast<std::size_t>(g) * g, 0.f);
            for (const auto& pc : w.cities)
                for (int j = 0; j < g; ++j)
                    for (int i = 0; i < g; ++i) {
                        const auto xz = cellPos(i, j);
                        if (std::fabs(xz.x - pc.origin.x) <= pc.halfExtent + cellW &&
                            std::fabs(xz.y - pc.origin.z) <= pc.halfExtent + cellW)
                            keepOut[static_cast<std::size_t>(i) + g * j] = 1.f;
                    }
        }
    }

    // --- hamlets (both modes): poisson sites by terrain + climate suitability
    if (p.settlementCount > 0 && g >= 8) {
        Rng hamRng(p.seed ^ 0xB0ADu);
        // site suitability: dry, flat, climate-suitable land; villages like to be near water
        auto siteWeight = [&](float x, float z) {
            if (w.heightAt(x, z) < w.waterLevelWorld + 0.5f) return 0.f;
            for (const auto& sp : specs) // keep apart from cities/villages
                if (dmath::hypot(x - sp.center.x, z - sp.center.y) < sp.radius + 26.f) return 0.f;
            const float slope = slopeMap[gridIdxAt(x, z)];
            float wgt = 1.f - smoothstep(0.22f, 0.55f, slope);
            const int b = siteBiome(x, z);
            if (b == static_cast<int>(Biome::Ocean) || b == static_cast<int>(Biome::Rock) ||
                b == static_cast<int>(Biome::Snow)) return 0.f;
            if (b == static_cast<int>(Biome::Desert)) wgt *= 0.3f;
            else if (b == static_cast<int>(Biome::Tundra)) wgt *= 0.5f;
            else if (b == static_cast<int>(Biome::Shore)) wgt *= 1.25f;
            if (w.heightAt(x, z) < w.waterLevelWorld + 3.f) wgt *= 1.4f;
            return wgt;
        };
        const auto sitePts = poissonScatter(half3 * 0.9f, p.settlementMinDist, p.settlementCount,
                                            siteWeight, hamRng);
        for (const auto& sp : sitePts) {
            // importance (flatness + water proximity) decides the road hierarchy hub role
            const float slope = slopeMap[gridIdxAt(sp.x, sp.y)];
            const float waterProx = w.heightAt(sp.x, sp.y) < w.waterLevelWorld + 3.f ? 1.f : 0.f;
            float imp = std::min(1.f, 0.30f + (1.f - std::min(1.f, slope / 0.55f)) * 0.40f +
                                          waterProx * 0.30f);
            if (worldMode) imp = std::min(imp, 0.62f); // hamlets hang off the village/city highways
            specs.push_back({sp, sp, 10.f + p.housesPerSettlement * 1.6f, imp,
                             SettlementKind::Hamlet, -1});
        }
    }

    // geo import step 2: the OSM roads, kept as drawn; the settlement roads merge into them
    std::vector<FixedRoad> geoRoads;
    if (importFit && p.geoFeatures && p.importedTerrain && p.geoRoads)
        geoRoads = geoFixedRoads(*p.geoFeatures, *p.importedTerrain, p.worldSize);
    if (!specs.empty() || !geoRoads.empty()) {
        std::vector<RoadSite> sites;
        for (std::size_t i = 0; i < specs.size(); ++i)
            sites.push_back({specs[i].hub, specs[i].importance, static_cast<int>(i)});
        RoadInput rin;
        rin.heightmap = &w.heightmap;
        rin.gridW = g;
        rin.gridH = g;
        rin.sizeX = p.worldSize;
        rin.sizeZ = p.worldSize;
        rin.heightScale = w.heightScale;
        rin.waterLevel = waterN;
        rin.flow = &w.flowmap;
        rin.biome = w.biome.empty() ? nullptr : &w.biome;
        rin.keepOut = keepOut.empty() ? nullptr : &keepOut;
        rin.sites = sites;
        rin.fixedRoads = std::move(geoRoads);
        rin.waterMask = w.waterMask.empty() ? nullptr : &w.waterMask;
        // Wohlstand/Tech-Level der Brücken = mittlere Siedlungs-Importance (reichere
        // Siedlungen -> Steinbogen/Fachwerk statt Holzsteg)
        RoadGenParams roadParams = p.roads;
        float techSum = 0.f;
        for (const RoadSite& rs : sites) techSum += rs.importance;
        if (!sites.empty()) roadParams.bridges.techLevel = std::min(1.f, std::max(0.f, techSum / sites.size()));
        RoadGenerator roadGen;
        RoadNetwork net = roadGen.generate(rin, roadParams);
        roadGen.carveTerrain(w.heightmap, net, roadParams); // bench + embankment into the terrain
        // the road bench must not nibble the city plates: re-level them (core only)
        for (const auto& pc : w.cities) {
            const float pn = pc.origin.y / w.heightScale;
            for (int j = 0; j < g; ++j)
                for (int i = 0; i < g; ++i) {
                    const auto xz = cellPos(i, j);
                    if (std::fabs(xz.x - pc.origin.x) <= pc.halfExtent + 2.f &&
                        std::fabs(xz.y - pc.origin.z) <= pc.halfExtent + 2.f)
                        w.heightmap[static_cast<std::size_t>(i) + g * j] = pn;
                }
        }
        w.roadMask = net.mask;
        w.rutMask = net.rutMask;
        // the city plate has its own streets: no landscape road mask/ruts under it (the frayed
        // mask of the gate road would otherwise reach a meter or two onto the plate)
        for (const auto& pc : w.cities)
            for (int j = 0; j < g; ++j)
                for (int i = 0; i < g; ++i) {
                    const auto xz = cellPos(i, j);
                    if (std::fabs(xz.x - pc.origin.x) <= pc.halfExtent &&
                        std::fabs(xz.y - pc.origin.z) <= pc.halfExtent) {
                        w.roadMask[static_cast<std::size_t>(i) + g * j] = 0.f;
                        w.rutMask[static_cast<std::size_t>(i) + g * j] = 0.f;
                    }
                }
        w.bridgeMask = net.bridgeMask;
        w.roadDistance = net.dist;
        // merge the road into the splatmap: a worn verge — the grass thins out (gone on the
        // carriageway) and mixes with gravel (rock) and some sand; the bright full-sand band of the first version read as a
        // pale frayed halo around every road
        for (int j = 0; j < g; ++j)
            for (int i = 0; i < g; ++i) {
                const std::size_t ci = static_cast<std::size_t>(i) + g * j;
                const float m = std::min(1.f, w.roadMask[ci]);
                if (m <= 0.003f) continue;
                const std::size_t idx = ci * 4;
                // no grass on the carriageway (m ~ 1: the GPU grass follows R), thinned on the verge
                const float grass = w.splatmap[idx + 0] / 255.f * (1.f - m);
                const float rock = std::max(w.splatmap[idx + 1] / 255.f, 0.35f * m);
                const float sand = std::max(w.splatmap[idx + 2] / 255.f, 0.3f * m);
                w.splatmap[idx + 0] = static_cast<unsigned char>(grass * 255.f);
                w.splatmap[idx + 1] = static_cast<unsigned char>(std::min(1.f, rock) * 255.f);
                w.splatmap[idx + 2] = static_cast<unsigned char>(std::min(1.f, sand) * 255.f);
            }

        // --- houses: road-facing, spaced by their footprint, each on a leveled pad
        HouseGenerator houseGen;
        Rng houseRng(p.seed ^ 0xB0ADu ^ 0x9E37u);
        const float roadEdge = p.roads.highwayWidth * 0.5f + p.roads.shoulderWidth;
        struct Pad { fuhgl::math::Vec2 c; float r; };
        std::vector<Pad> pads;
        // geo import step 3: the OSM building footprints. Small detached, nearly rectangular
        // houses become HouseGenerator houses (oriented box of the footprint, area-preserving,
        // front door toward the nearest road); everything else (row and block buildings, L/U
        // shapes, large or tall buildings) is extruded from its real outline with
        // buildFootprintBuilding() — party walls shared with a neighbor get no windows and a
        // vertical gable. The procedural hamlet houses below keep off them (pads / blockers).
        struct GeoFootprint {
            std::vector<fuhgl::math::Vec2> ring; // world XZ, CCW, cleaned
            std::vector<char> party;
            const GeoBuilding* src = nullptr;
            fuhgl::math::Vec2 front{0.f, 0.f};
            std::uint32_t seed = 0;
        };
        std::vector<GeoFootprint> geoFootprints;
        const float geoUpm = importFit && importFit->unitsPerMeter > 0.f ? importFit->unitsPerMeter : 1.f;
        if (importFit && p.geoFeatures && p.importedTerrain && p.geoBuildings) {
            const float upm = geoUpm;
            const float halfW = 0.5f * p.worldSize * 0.995f;
            // 1. world outlines
            struct Cand { std::vector<fuhgl::math::Vec2> ring; const GeoBuilding* src; std::uint32_t idx; };
            std::vector<Cand> cands;
            std::uint32_t bi = 0;
            for (const GeoBuilding& gb : p.geoFeatures->buildings) {
                ++bi;
                std::vector<fuhgl::math::Vec2> raw;
                raw.reserve(gb.ring.size());
                for (const auto& px : gb.ring) raw.push_back(importedPixelToWorld(*p.importedTerrain, p.worldSize, px));
                if (raw.size() > 3 && dmath::hypot(raw.front().x - raw.back().x, raw.front().y - raw.back().y) < 1e-4f)
                    raw.pop_back();
                std::vector<fuhgl::math::Vec2> ring = cleanFootprint(raw, 0.3f * upm);
                if (ring.size() < 3) continue;
                if (footprintSignedArea(ring) < 6.f * upm * upm) continue; // too small for a house
                bool inside = true;
                for (const auto& v : ring)
                    if (std::fabs(v.x) > halfW || std::fabs(v.y) > halfW) { inside = false; break; }
                if (!inside) continue;
                cands.push_back({std::move(ring), &gb, bi});
            }
            // 2. party walls: an edge that runs along another building's edge (3 samples, >= 2 hit)
            const float tol = 0.6f * upm, bucket = 16.f * upm;
            const int nb = std::max(1, static_cast<int>(p.worldSize / bucket) + 1);
            std::vector<std::vector<std::pair<std::uint32_t, std::uint32_t>>> grid(static_cast<std::size_t>(nb) * nb);
            auto bucketOf = [&](float v) { return std::min(nb - 1, std::max(0, static_cast<int>((v + 0.5f * p.worldSize) / bucket))); };
            for (std::uint32_t ci = 0; ci < cands.size(); ++ci) {
                const auto& r = cands[ci].ring;
                for (std::uint32_t e = 0; e < r.size(); ++e) {
                    const auto &a = r[e], &b = r[(e + 1) % r.size()];
                    const int x0 = bucketOf(std::min(a.x, b.x) - tol), x1 = bucketOf(std::max(a.x, b.x) + tol);
                    const int z0 = bucketOf(std::min(a.y, b.y) - tol), z1 = bucketOf(std::max(a.y, b.y) + tol);
                    for (int z = z0; z <= z1; ++z)
                        for (int x = x0; x <= x1; ++x) grid[static_cast<std::size_t>(x) + static_cast<std::size_t>(nb) * z].push_back({ci, e});
                }
            }
            std::vector<std::vector<char>> party(cands.size());
            for (std::uint32_t ci = 0; ci < cands.size(); ++ci) {
                const auto& r = cands[ci].ring;
                party[ci].assign(r.size(), 0);
                for (std::size_t e = 0; e < r.size(); ++e) {
                    const auto &a = r[e], &b = r[(e + 1) % r.size()];
                    const float el = dmath::hypot(b.x - a.x, b.y - a.y);
                    if (el < 1e-4f) continue;
                    const float dx = (b.x - a.x) / el, dz = (b.y - a.y) / el;
                    int hits = 0;
                    for (int sIdx = 1; sIdx <= 3; ++sIdx) {
                        const float t = 0.25f * sIdx;
                        const float px = a.x + (b.x - a.x) * t, pz = a.y + (b.y - a.y) * t;
                        bool hit = false;
                        for (const auto& se : grid[static_cast<std::size_t>(bucketOf(px)) + static_cast<std::size_t>(nb) * bucketOf(pz)]) {
                            if (se.first == ci) continue;
                            const auto& o = cands[se.first].ring;
                            const auto &c = o[se.second], &d = o[(se.second + 1) % o.size()];
                            const float ex = d.x - c.x, ez = d.y - c.y;
                            const float l2 = ex * ex + ez * ez;
                            if (l2 < 1e-8f) continue;
                            if (std::fabs(dx * ez - dz * ex) / std::sqrt(l2) > 0.3f) continue; // not parallel
                            const float u = std::min(1.f, std::max(0.f, ((px - c.x) * ex + (pz - c.y) * ez) / l2));
                            if (dmath::hypot(px - c.x - ex * u, pz - c.y - ez * u) <= tol) { hit = true; break; }
                        }
                        hits += hit ? 1 : 0;
                    }
                    party[ci][e] = hits >= 2 ? 1 : 0;
                }
            }
            // 3. HouseGenerator house or footprint building
            for (std::uint32_t ci = 0; ci < cands.size(); ++ci) {
                const GeoBuilding& gb = *cands[ci].src;
                const std::vector<fuhgl::math::Vec2>& ring = cands[ci].ring;
                const std::uint32_t seed = p.seed ^ 0x6E0Bu ^ (cands[ci].idx * 2654435761u);
                const float area = footprintSignedArea(ring);
                const Obb2 ob = computeObb(ring);
                const float hx = ob.center.x, hz = ob.center.y;
                if (w.waterMask.size() == static_cast<std::size_t>(g) * g && w.waterMask[gridIdxAt(hx, hz)]) continue;
                // front: down the road-distance gradient
                float fx = 0.f, fz = 0.f;
                if (!w.roadDistance.empty()) {
                    const float e = std::max(1.f, cellWorld(p, g));
                    fx = -(w.roadDistanceAt(hx + e, hz) - w.roadDistanceAt(hx - e, hz));
                    fz = -(w.roadDistanceAt(hx, hz + e) - w.roadDistanceAt(hx, hz - e));
                }
                float lenU = 2.f * ob.halfU, lenV = 2.f * ob.halfV;
                if (lenU < 1e-3f || lenV < 1e-3f) continue;
                const int floors = geoBuildingFloors(gb);
                const bool attached = std::any_of(party[ci].begin(), party[ci].end(), [](char c) { return c != 0; });
                const float boxFill = area / (lenU * lenV);
                const bool simpleHouse = !attached && boxFill >= 0.85f && area <= 220.f * upm * upm && floors <= 3 &&
                                         gb.roofShape != "flat" && !p.geoFootprintBuildingsOnly &&
                                         p.era != Era::Medieval;
                if (!simpleHouse) {
                    const float fl = dmath::hypot(fx, fz);
                    GeoFootprint fp;
                    fp.ring = ring;
                    fp.party = party[ci];
                    fp.src = &gb;
                    fp.front = fl > 1e-6f ? fuhgl::math::Vec2{fx / fl, fz / fl} : fuhgl::math::Vec2{0.f, 0.f};
                    fp.seed = seed;
                    blockers.push_back(Blocker::polygon(ring));
                    geoFootprints.push_back(std::move(fp));
                    continue;
                }
                const float fill = std::sqrt(std::min(1.f, boxFill)); // same area
                lenU = std::max(2.5f * upm, lenU * fill);
                lenV = std::max(2.5f * upm, lenV * fill);
                // front snapped to one of the four box sides
                const fuhgl::math::Vec2 sides[4] = {ob.axisV, {-ob.axisV.x, -ob.axisV.y}, ob.axisU, {-ob.axisU.x, -ob.axisU.y}};
                int best = 0;
                float bestDot = -1e30f;
                for (int k = 0; k < 4; ++k) {
                    const float d = sides[k].x * fx + sides[k].y * fz;
                    if (d > bestDot + 1e-6f) { bestDot = d; best = k; }
                }
                const fuhgl::math::Vec2 front = sides[best];
                const bool alongU = best >= 2; // the door looks along U: depth = U, width = V
                const float width = alongU ? lenV : lenU, depth = alongU ? lenU : lenV;
                const std::size_t cidx = gridIdxAt(hx, hz);
                BuildingContext ctx;
                ctx.era = p.era;
                ctx.temperature = w.temperature.empty() ? 0.5f : w.temperature[cidx];
                ctx.humidity = w.humidity.empty() ? 0.5f : w.humidity[cidx];
                ctx.precipitation = ctx.humidity;
                ctx.wealth = std::min(1.f, std::max(0.f, 0.5f + noise.fbm2(hx * 0.01f + 3.1f, hz * 0.01f + 7.7f, 3,
                                                                            Noise::Base::Simplex) * 0.35f));
                ctx.density = floors >= 4 ? 0.8f : floors >= 3 ? 0.55f : 0.3f;
                ctx.biome = w.biome.empty() ? -1 : w.biome[cidx];
                const HouseStyle style = floors >= 6 ? HouseStyle::Highrise
                                         : (floors >= 3 || gb.type == "apartments" || gb.type == "commercial" ||
                                            gb.type == "retail") ? HouseStyle::Town
                                                                 : HouseStyle::Village;
                HouseGenerator::Params hp = HouseGenerator::randomParams(style, std::max(width, depth) / upm, seed, ctx);
                hp.seed = seed;
                hp.width = width / upm; // the generator works in meters
                hp.depth = depth / upm;
                hp.floors = floors;
                hp.interior = p.geoBuildingInteriors;
                const HouseMesh hm = houseGen.generate(hp);
                PlacedMesh pm;
                pm.mesh = hm.walls;
                pm.detailMesh = hm.details;
                pm.roofMesh = hm.roof;
                pm.glassMesh = hm.glass;
                pm.interiorMesh = hm.interior;
                pm.doorMesh = hm.doors;
                pm.roofType = static_cast<int>(hm.spec.roofType);
                pm.facade = static_cast<int>(hm.spec.facade);
                pm.roofMaterial = static_cast<int>(hm.spec.roofMaterial);
                pm.position = {hx, 0.f, hz}; // y after the pads are leveled
                pm.rotY = dmath::atan2(front.x, front.y);
                pm.scale = upm;
                w.buildings.push_back(std::move(pm));
                const float r = 0.55f * std::sqrt(width * depth);
                pads.push_back({{hx, hz}, r});
                blockers.push_back(Blocker::disc({hx, hz}, 0.5f * dmath::hypot(width, depth)));
            }
        }
        for (std::size_t si = 0; si < specs.size(); ++si) {
            const SiteSpec& sp = specs[si];
            Settlement set;
            set.center = sp.center;
            set.roadHub = sp.hub;
            set.radius = sp.radius;
            set.importance = sp.importance;
            set.biome = siteBiome(sp.center.x, sp.center.y);
            set.kind = sp.kind;
            set.city = sp.city;
            set.firstHouse = w.buildings.size();
            if (sp.kind == SettlementKind::City) { // houses live in the PlacedCity
                w.settlements.push_back(set);
                continue;
            }
            const bool village = sp.kind == SettlementKind::Village;
            const int count = village ? p.housesPerVillage : p.housesPerSettlement;
            const std::size_t cidx = gridIdxAt(sp.center.x, sp.center.y);
            const float temp = w.temperature.empty() ? 0.6f : w.temperature[cidx];
            const float hum = w.humidity.empty() ? 0.5f : w.humidity[cidx];
            const float waterProx = w.heightAt(sp.center.x, sp.center.y) < w.waterLevelWorld + 2.5f ? 1.f : 0.f;
            for (int k = 0; k < count; ++k) {
                const std::uint32_t houseSeed =
                    p.seed ^ 0x5E77u ^ (static_cast<std::uint32_t>(si) * 2654435761u) ^
                    (static_cast<std::uint32_t>(k) * 40503u);
                bool ok = false;
                float hx = 0.f, hz = 0.f, rotY = 0.f, radius = 4.f;
                HouseGenerator::Params hp;
                // tries 0..47: frontage only (a front yard to the road); then anywhere in the
                // settlement (back rows face the center)
                for (int t = 0; t < 160 && !ok; ++t) {
                    const bool frontage = t < 48 && !w.roadDistance.empty();
                    const bool relaxed = t >= 110; // last resort: tighter setback, steeper ground
                    const float ang = houseRng.nextf() * 2.f * fuhgl::math::kPi;
                    const float r = std::sqrt(houseRng.nextf()) * sp.radius;
                    hx = sp.center.x + dmath::cos(ang) * r;
                    hz = sp.center.y + dmath::sin(ang) * r;
                    if (std::fabs(hx) > half3 * 0.95f || std::fabs(hz) > half3 * 0.95f) continue;
                    if (w.heightAt(hx, hz) < w.waterLevelWorld + 0.35f) continue;
                    if (slopeMap[gridIdxAt(hx, hz)] > (relaxed ? 1.2f : 0.75f)) continue; // no houses on cliffs
                    BuildingContext ctx;
                    ctx.era = p.era;
                    ctx.temperature = temp;
                    ctx.humidity = hum;
                    ctx.precipitation = hum;
                    ctx.waterProximity = waterProx;
                    ctx.wealth = std::min(1.f, std::max(0.f, 0.25f + sp.importance * 0.5f +
                        noise.fbm2(hx * 0.05f + 11.1f, hz * 0.05f + 5.3f, 3, Noise::Base::Simplex) * 0.3f));
                    const float dc = dmath::hypot(hx - sp.center.x, hz - sp.center.y);
                    ctx.density = village ? 0.45f - 0.3f * dc / sp.radius : 0.15f;
                    ctx.biome = set.biome;
                    ctx.soilColor = fuhgl::math::Vec3{0.36f, 0.29f, 0.21f} *
                                    (0.85f + 0.3f * noise.value2(hx * 0.09f + 5.5f, hz * 0.09f));
                    // village core: town houses around the green; elsewhere village houses
                    const bool townHouse = village && dc < sp.radius * 0.38f;
                    hp = HouseGenerator::randomParams(townHouse ? HouseStyle::Town : HouseStyle::Village,
                                                      townHouse ? 8.f : 7.f, houseSeed, ctx);
                    hp.seed = houseSeed;
                    hp.width *= 0.8f + 0.4f * noise.value2(hx * 0.07f, hz * 0.07f + 3.3f);
                    hp.depth *= 0.8f + 0.4f * noise.value2(hz * 0.06f + 1.7f, hx * 0.06f);
                    radius = 0.5f * dmath::hypot(hp.width, hp.depth) + 1.3f; // + annex/porch/eaves
                    const float rd = w.roadDistance.empty() ? 1e9f : w.roadDistanceAt(hx, hz);
                    const float minRoad = relaxed ? p.roads.highwayWidth * 0.5f + radius * 0.5f
                                                  : roadEdge + radius * 0.75f;
                    if (rd < minRoad) continue;                          // off the carriageway
                    if (frontage && rd > minRoad + 5.f) continue;        // front yard to the road
                    bool clash = false;                                  // footprint spacing
                    for (const Pad& o : pads)
                        if (dmath::hypot(hx - o.c.x, hz - o.c.y) < radius + o.r + (relaxed ? 0.2f : 0.8f)) { clash = true; break; }
                    if (clash) continue;
                    // orientation: the front door (local +z) faces the road (negative road-
                    // distance gradient) at the frontage, else the settlement center
                    float fx = sp.center.x - hx, fz = sp.center.y - hz;
                    if (rd < minRoad + 9.f) {
                        const float e = 1.f;
                        fx = -(w.roadDistanceAt(hx + e, hz) - w.roadDistanceAt(hx - e, hz));
                        fz = -(w.roadDistanceAt(hx, hz + e) - w.roadDistanceAt(hx, hz - e));
                    }
                    if (fx * fx + fz * fz < 1e-6f) { fx = dmath::cos(ang); fz = dmath::sin(ang); }
                    rotY = dmath::atan2(fx, fz);
                    ok = true;
                }
                if (!ok) continue;
                const HouseMesh hm = houseGen.generate(hp);
                PlacedMesh pm;
                pm.mesh = hm.walls;
                pm.detailMesh = hm.details;
                pm.roofMesh = hm.roof;
                pm.glassMesh = hm.glass;
                pm.interiorMesh = hm.interior;
                pm.doorMesh = hm.doors;
                pm.roofType = static_cast<int>(hm.spec.roofType);
                pm.facade = static_cast<int>(hm.spec.facade);
                pm.roofMaterial = static_cast<int>(hm.spec.roofMaterial);
                pm.position = {hx, 0.f, hz}; // y after the pads are leveled
                pm.rotY = rotY;
                w.buildings.push_back(std::move(pm));
                pads.push_back({{hx, hz}, radius});
                blockers.push_back(Blocker::disc({hx, hz}, radius));
                ++set.houseCount;
            }
            w.settlements.push_back(set);
        }
        // castle (Burg / Roman fort / Schloss) on a hill near the most important settlement:
        // highest, gentle ground 40..110 m from its centre, clear of roads, water and houses;
        // a leveled pad like the houses below
        if (p.civicBuildings && !w.settlements.empty()) {
            const Settlement* main = &w.settlements.front();
            for (const auto& st : w.settlements)
                if (st.importance > main->importance) main = &st;
            const float size = 26.f, padR = size * 0.78f;
            float bestScore = -1e30f;
            fuhgl::math::Vec2 best{0.f, 0.f};
            for (int j = 2; j + 2 < g; j += 2)
                for (int i = 2; i + 2 < g; i += 2) {
                    const auto xz = cellPos(i, j);
                    const float dc = dmath::hypot(xz.x - main->center.x, xz.y - main->center.y);
                    if (dc < 40.f || dc > 110.f) continue;
                    const std::size_t idx = static_cast<std::size_t>(i) + g * j;
                    if (w.heightmap[idx] < waterN + 0.03f) continue;
                    if (!w.roadDistance.empty() && w.roadDistance[idx] < padR + 4.f) continue;
                    if (std::fabs(xz.x) > w.sizeX * 0.5f - padR - 6.f || std::fabs(xz.y) > w.sizeZ * 0.5f - padR - 6.f) continue;
                    bool clear = true;
                    for (const auto& bl : blockers)
                        if (bl.contains(xz.x, xz.y, padR + 3.f)) { clear = false; break; }
                    if (!clear) continue;
                    // relief over the footprint: lower is better (less leveling, no cliff edge)
                    float hmin = 1e9f, hmax = -1e9f;
                    for (int a = 0; a < 8; ++a) {
                        const float ang = a * fuhgl::math::kPi * 0.25f;
                        const float hh = w.heightAt(xz.x + dmath::cos(ang) * padR, xz.y + dmath::sin(ang) * padR);
                        hmin = std::min(hmin, hh);
                        hmax = std::max(hmax, hh);
                    }
                    if (hmin < w.waterLevelWorld + 0.5f) continue;
                    const float score = w.heightAt(xz.x, xz.y) - 1.6f * (hmax - hmin) - 0.02f * dc;
                    if (score > bestScore) { bestScore = score; best = xz; }
                }
            if (bestScore > -1e29f) {
                const LandmarkMesh lm = makeCastle(p.era, size, p.seed ^ 0xCA57u);
                PlacedMesh pm;
                pm.mesh = lm.walls;
                pm.roofMesh = lm.roof;
                pm.detailMesh = lm.details;
                pm.interiorMesh = lm.interior;
                pm.facade = static_cast<int>(FacadeMaterial::Stone);
                pm.roofType = static_cast<int>(CivicKind::Castle);
                pm.position = {best.x, 0.f, best.y};
                // gate (+z local) towards the settlement
                pm.rotY = dmath::atan2(main->center.x - best.x, main->center.y - best.y);
                w.landmarks.push_back(std::move(pm));
                pads.push_back({best, padR});
                blockers.push_back(Blocker::disc(best, padR + 2.f));
            }
        }
        // level a pad under every house (no house hangs over a slope or sinks into it): target
        // = mean ground over the footprint, full weight inside, smooth blend ring outside;
        // the blend fades out on the road bench so the carriageway stays as carved
        for (const Pad& pd : pads) {
            float sum = 0.f;
            int n = 0;
            for (int a = 0; a < 8; ++a) {
                const float ang = a * fuhgl::math::kPi * 0.25f;
                sum += w.heightAt(pd.c.x + dmath::cos(ang) * pd.r * 0.7f, pd.c.y + dmath::sin(ang) * pd.r * 0.7f);
                ++n;
            }
            sum += w.heightAt(pd.c.x, pd.c.y) * 2.f;
            n += 2;
            const float target = std::max(sum / n, w.waterLevelWorld + 0.35f) / w.heightScale;
            const float outer = pd.r + 3.f;
            const float cellsR = outer / cellWorld(p, g) + 1.f;
            const std::size_t c0 = gridIdxAt(pd.c.x, pd.c.y);
            const int ci = static_cast<int>(c0 % g), cj = static_cast<int>(c0 / g);
            for (int j = std::max(0, cj - static_cast<int>(cellsR)); j <= std::min(g - 1, cj + static_cast<int>(cellsR)); ++j)
                for (int i = std::max(0, ci - static_cast<int>(cellsR)); i <= std::min(g - 1, ci + static_cast<int>(cellsR)); ++i) {
                    const auto xz = cellPos(i, j);
                    const float d = dmath::hypot(xz.x - pd.c.x, xz.y - pd.c.y);
                    const std::size_t idx = static_cast<std::size_t>(i) + g * j;
                    float t = 1.f - smoothstep(pd.r * 0.85f, outer, d);
                    // the footprint itself is always leveled (a shore house gets its plinth
                    // filled up); the blend ring fades out on the road bench and in the water
                    const bool footprint = d <= pd.r * 0.85f;
                    if (!footprint) {
                        t *= 1.f - std::min(1.f, w.roadMask[idx] * 1.5f);
                        if (w.heightmap[idx] < waterN) continue;
                    }
                    if (t <= 0.f) continue;
                    w.heightmap[idx] = w.heightmap[idx] * (1.f - t) + target * t;
                    // yard: trampled ground under the house, no grass blades through the floor
                    if (d < pd.r) w.splatmap[idx * 4 + 0] = static_cast<unsigned char>(w.splatmap[idx * 4 + 0] * 0.3f);
                }
        }
        for (auto& b : w.buildings) b.position.y = w.heightAt(b.position.x, b.position.z);
        // no grass through the floor: trampled / paved ground inside the outline
        const auto clearGround = [&](const std::vector<fuhgl::math::Vec2>& ring) {
            float bx0 = 1e30f, bx1 = -1e30f, bz0 = 1e30f, bz1 = -1e30f;
            for (const auto& v : ring) {
                bx0 = std::min(bx0, v.x); bx1 = std::max(bx1, v.x);
                bz0 = std::min(bz0, v.y); bz1 = std::max(bz1, v.y);
            }
            const Blocker inside = Blocker::polygon(ring);
            const std::size_t i0 = gridIdxAt(bx0, bz0), i1 = gridIdxAt(bx1, bz1);
            for (int j = static_cast<int>(i0 / g); j <= static_cast<int>(i1 / g); ++j)
                for (int i = static_cast<int>(i0 % g); i <= static_cast<int>(i1 % g); ++i) {
                    const auto xz = cellPos(i, j);
                    if (inside.contains(xz.x, xz.y, 0.f))
                        w.splatmap[(static_cast<std::size_t>(i) + g * j) * 4 + 0] = 0;
                }
        };
        // Medieval worlds: today's outlines only say where houses stand. Every outline becomes a few
        // narrow, crooked half-timbered houses, churches become a medieval church.
        if (p.era == Era::Medieval && !geoFootprints.empty()) {
            const float upm = geoUpm;
            const auto isType = [](const GeoBuilding& gb, std::initializer_list<const char*> l) {
                for (const char* t : l)
                    if (gb.type == t) return true;
                return false;
            };
            struct Lot { MedievalPlot plot; std::size_t footprint; }; // plot in meters, world axes
            std::vector<Lot> lots;
            for (std::size_t f = 0; f < geoFootprints.size(); ++f) {
                if (isType(*geoFootprints[f].src, {"church", "cathedral", "chapel"})) continue;
                std::vector<fuhgl::math::Vec2> ring;
                for (const auto& v : geoFootprints[f].ring) ring.push_back(v * (1.f / upm));
                for (const MedievalPlot& plot : medievalPlots(ring, geoFootprints[f].seed)) lots.push_back({plot, f});
            }
            std::size_t firstLot = 0;
            for (std::size_t f = 0; f < geoFootprints.size(); ++f) {
                const GeoFootprint& fp = geoFootprints[f];
                clearGround(fp.ring);
                Rng brng(fp.seed);
                if (isType(*fp.src, {"church", "cathedral", "chapel"})) {
                    const Obb2 ob = computeObb(fp.ring);
                    const bool alongU = ob.halfU >= ob.halfV;
                    const float size = std::clamp(2.f * std::max(ob.halfU, ob.halfV) / upm, 14.f, 34.f);
                    const fuhgl::math::Vec2 axis = alongU ? ob.axisU : ob.axisV;
                    const LandmarkMesh lm = makeChurch(size, fp.seed);
                    PlacedMesh pm;
                    pm.mesh = lm.walls;
                    pm.roofMesh = lm.roof;
                    pm.detailMesh = lm.details;
                    pm.interiorMesh = lm.interior;
                    pm.facade = static_cast<int>(FacadeMaterial::Stone);
                    pm.roofMaterial = static_cast<int>(RoofMaterial::ClayTiles);
                    // the landmark is plain coloured: give it the metric UVs and light tints the house materials expect
                    const auto dress = [](fuhgl::render::MeshData& md, const fuhgl::math::Vec2& tile, const fuhgl::math::Vec3& tint) {
                        for (std::size_t v = 0; v + 10 < md.vertices.size(); v += 11) {
                            float* q = &md.vertices[v];
                            const bool alongZ = std::fabs(q[3]) > std::fabs(q[5]), level = std::fabs(q[4]) > 0.9f;
                            const float slope = std::max(0.35f, dmath::sqrt(std::max(0.f, 1.f - q[4] * q[4])));
                            q[6] = tint.x; q[7] = tint.y; q[8] = tint.z;
                            q[9] = (alongZ && !level ? q[2] : q[0]) / tile.x;
                            q[10] = (level ? q[2] : q[1] / slope) / tile.y;
                        }
                    };
                    dress(pm.mesh, facadeTileMeters(FacadeMaterial::Stone), {0.95f, 0.93f, 0.88f});
                    dress(pm.roofMesh, roofTileMeters(RoofMaterial::ClayTiles), {0.86f, 0.84f, 0.80f});
                    pm.position = {ob.center.x, w.heightAt(ob.center.x, ob.center.y), ob.center.y};
                    pm.rotY = dmath::atan2(-axis.x, -axis.y);
                    pm.scale = upm;
                    w.buildings.push_back(std::move(pm));
                    continue;
                }
                std::size_t endLot = firstLot;
                while (endLot < lots.size() && lots[endLot].footprint == f) ++endLot;
                fuhgl::math::Vec2 c{0.f, 0.f};
                for (const auto& v : fp.ring) c = c + v;
                c = c * (1.f / static_cast<float>(fp.ring.size()));
                const float y0 = w.heightAt(c.x, c.y);
                const float areaM = footprintSignedArea(fp.ring) / (upm * upm);
                const bool barn = areaM < 38.f || isType(*fp.src, {"garage", "garages", "shed", "carport", "hut", "greenhouse", "kiosk", "toilets", "service"});
                const float roofRoll = brng.nextf();
                // one draw per material and outline, not per house; [covering] and [facade]
                std::map<int, fuhgl::render::MeshData> roofs, facades;
                PlacedMesh houses;
                for (std::size_t l = firstLot; l < endLot; ++l) {
                    const MedievalPlot& plot = lots[l].plot;
                    const fuhgl::math::Vec2 ax = plot.axis, az{-plot.axis.y, plot.axis.x};
                    HalfTimberedParams hp;
                    hp.flatBeams = p.flatBeams;
                    hp.width = plot.width;
                    hp.depth = plot.depth;
                    hp.seed = fp.seed + static_cast<std::uint32_t>(l - firstLot) * 7919u;
                    hp.barn = barn;
                    hp.crooked = 1.4f;
                    const fuhgl::math::Vec2 out[4] = {ax, {-ax.x, -ax.y}, az, {-az.x, -az.y}};
                    float bestFront = -1e30f;
                    for (int side = 0; side < 4; ++side) {
                        const float reach = (side < 2 ? plot.width : plot.depth) * 0.5f + 0.8f;
                        const float span = side < 2 ? plot.depth : plot.width;
                        const fuhgl::math::Vec2 t = side < 2 ? az : ax;
                        int hits = 0;
                        for (int k = -1; k <= 1; ++k) {
                            const fuhgl::math::Vec2 q = plot.center + out[side] * reach + t * (span * 0.33f * k);
                            for (std::size_t o = 0; o < lots.size(); ++o) {
                                if (o == l) continue;
                                const fuhgl::math::Vec2 e = lots[o].plot.center - q;
                                if (std::fabs(e.x) > 30.f || std::fabs(e.y) > 30.f || !lots[o].plot.contains(q)) continue;
                                ++hits;
                                break;
                            }
                        }
                        hp.party[side] = hits >= 2;
                        const float facing = out[side].x * fp.front.x + out[side].y * fp.front.y - (hits >= 2 ? 10.f : 0.f);
                        if (facing > bestFront) { bestFront = facing; hp.doorSide = hits >= 2 ? -1 : side; }
                    }
                    hp.groundMin = 1e30f;
                    hp.groundMax = -1e30f;
                    for (int corner = 0; corner < 5; ++corner) {
                        const float sx = corner == 4 ? 0.f : (corner & 1) ? 0.5f : -0.5f, sz = corner == 4 ? 0.f : (corner & 2) ? 0.5f : -0.5f;
                        const fuhgl::math::Vec2 q = (plot.center + ax * (plot.width * sx) + az * (plot.depth * sz)) * upm;
                        const float dy = (w.heightAt(q.x, q.y) - y0) / upm;
                        hp.groundMin = std::min(hp.groundMin, dy);
                        hp.groundMax = std::max(hp.groundMax, dy);
                    }
                    const bool large = plot.width * plot.depth > 60.f;
                    hp.floors = barn ? 1 : large ? (brng.nextf() < 0.3f ? 3 : 2) : (brng.nextf() < 0.35f ? 1 : 2);
                    hp.floorHeight = 2.6f + 0.35f * brng.nextf();
                    hp.roofPitchDeg = (barn ? 42.f : 49.f) + 8.f * brng.nextf();
                    hp.jetty = 0.18f + 0.2f * brng.nextf();
                    // Every house its own: thatch on free-standing houses (a town fears the fire), tiles and shingles
                    // in the rows; bare frames, boarded storeys or gables, now and then a house of stone.
                    const bool row = hp.party[0] || hp.party[1] || hp.party[2] || hp.party[3];
                    const float cover = l == firstLot ? roofRoll : brng.nextf(), skin = brng.nextf();
                    const float thatch = barn ? 0.5f : row ? 0.06f : large ? 0.3f : 0.6f, shingles = barn ? 1.f : thatch + (row ? 0.3f : 0.22f);
                    hp.roofMaterial = cover < thatch ? RoofMaterial::Thatch : cover < shingles ? RoofMaterial::WoodShingles : RoofMaterial::ClayTiles;
                    hp.stoneGround = brng.nextf() < 0.3f;
                    if (!barn) {
                        if (skin < 0.14f) hp.stoneFloors = hp.floors, hp.jetty = 0.f, hp.boardsFrom = hp.floors;
                        else if (skin < 0.36f) hp.boardsFrom = hp.floors > 1 ? 1 : 0;
                        else if (skin < 0.56f) hp.boardsFrom = hp.floors;
                        if (hp.roofMaterial == RoofMaterial::Thatch) hp.roofPitchDeg = 50.f + 5.f * brng.nextf(), hp.halfHip = 0.35f + 0.2f * brng.nextf();
                        else if (brng.nextf() < 0.25f) hp.halfHip = 0.25f + 0.15f * brng.nextf();
                    }
                    static const fuhgl::math::Vec3 cladding[5] = { // fresh, weathered grey, tarred, ochre, reddish
                        {0.78f, 0.62f, 0.46f}, {0.66f, 0.64f, 0.60f}, {0.40f, 0.33f, 0.28f}, {0.86f, 0.68f, 0.42f}, {0.72f, 0.44f, 0.34f}};
                    hp.boardTint = cladding[brng.next() % 5u];
                    // lime-washed panels, mostly white, some ochre, rose or grey
                    static const fuhgl::math::Vec3 lime[8] = {
                        {0.97f, 0.95f, 0.89f}, {0.96f, 0.93f, 0.85f}, {0.98f, 0.96f, 0.92f}, {0.95f, 0.91f, 0.80f},
                        {0.97f, 0.94f, 0.87f}, {0.93f, 0.80f, 0.56f}, {0.92f, 0.76f, 0.64f}, {0.84f, 0.84f, 0.80f}};
                    static const fuhgl::math::Vec3 wood[4] = {
                        {0.23f, 0.14f, 0.085f}, {0.18f, 0.11f, 0.07f}, {0.29f, 0.17f, 0.10f}, {0.25f, 0.18f, 0.13f}};
                    hp.wallTint = barn ? fuhgl::math::Vec3{0.62f, 0.50f, 0.40f} : lime[brng.next() % 8u];
                    hp.timberColor = wood[brng.next() % 4u];
                    static const fuhgl::math::Vec3 tiles[4] = { // red, brown, dark with age, mossy
                        {0.84f, 0.86f, 0.82f}, {0.70f, 0.84f, 0.80f}, {0.58f, 0.72f, 0.74f}, {0.64f, 0.88f, 0.70f}};
                    hp.roofTint = (hp.roofMaterial == RoofMaterial::ClayTiles ? tiles[brng.next() % 4u] : fuhgl::math::Vec3{0.92f, 0.89f, 0.84f}) *
                                  (0.82f + 0.3f * brng.nextf());
                    HalfTimberedMesh hm = buildHalfTimberedHouse(hp);
                    const fuhgl::math::Vec2 off = plot.center - c * (1.f / upm);
                    const auto append = [&](fuhgl::render::MeshData& dst, fuhgl::render::MeshData& src) {
                        for (std::size_t v = 0; v + 10 < src.vertices.size(); v += 11)
                            for (std::size_t part = 0; part < 6; part += 3) { // position, then normal
                                float* q = &src.vertices[v + part];
                                const float x = q[0], z = q[2];
                                q[0] = ax.x * x + az.x * z + (part == 0 ? off.x : 0.f);
                                q[2] = ax.y * x + az.y * z + (part == 0 ? off.y : 0.f);
                            }
                        appendMeshData(dst, src);
                    };
                    append(facades[static_cast<int>(barn ? FacadeMaterial::Wood : FacadeMaterial::Plaster)], hm.walls);
                    if (hm.boards.vertexCount() > 0) append(facades[static_cast<int>(FacadeMaterial::Wood)], hm.boards);
                    append(roofs[static_cast<int>(hp.roofMaterial)], hm.roof);
                    append(houses.detailMesh, hm.details);
                    append(houses.glassMesh, hm.glass);
                    append(facades[static_cast<int>(FacadeMaterial::Stone)], hm.stone);
                }
                firstLot = endLot;
                if (facades.empty()) continue;
                // Each placed mesh holds one facade and one covering; the first also the beams and panes.
                houses.roofType = static_cast<int>(RoofType::Gable);
                for (bool first = true; !facades.empty() || !roofs.empty(); first = false) {
                    PlacedMesh part = first ? std::move(houses) : PlacedMesh{};
                    part.roofType = static_cast<int>(RoofType::Gable);
                    const int main = static_cast<int>(barn ? FacadeMaterial::Wood : FacadeMaterial::Plaster);
                    if (const auto wall = first && facades.count(main) ? facades.find(main) : facades.begin(); wall != facades.end()) {
                        part.facade = wall->first;
                        part.mesh = std::move(wall->second);
                        facades.erase(wall);
                    }
                    if (const auto roof = roofs.begin(); roof != roofs.end()) {
                        part.roofMaterial = roof->first;
                        part.roofMesh = std::move(roof->second);
                        roofs.erase(roof);
                    }
                    part.position = {c.x, y0, c.y};
                    part.scale = upm;
                    w.buildings.push_back(std::move(part));
                }
            }
            geoFootprints.clear();
        }
        // geo footprint buildings on the final terrain (no pad: the plinth follows the slope)
        for (const GeoFootprint& fp : geoFootprints) {
            const float upm = geoUpm;
            fuhgl::math::Vec2 c{0.f, 0.f};
            for (const auto& v : fp.ring) c = c + v;
            c = c * (1.f / static_cast<float>(fp.ring.size()));
            const float y0 = w.heightAt(c.x, c.y);
            float gMin = 0.f, gMax = 0.f;
            FootprintBuildingParams bp;
            bp.ring.reserve(fp.ring.size());
            for (const auto& v : fp.ring) {
                const float dy = (w.heightAt(v.x, v.y) - y0) / upm;
                gMin = std::min(gMin, dy);
                gMax = std::max(gMax, dy);
                bp.ring.push_back({(v.x - c.x) / upm, (v.y - c.y) / upm});
            }
            bp.partyWall = fp.party;
            bp.groundMin = gMin;
            bp.groundMax = gMax;
            const GeoBuilding& gb = *fp.src;
            const float areaM = footprintSignedArea(bp.ring);
            Rng brng(fp.seed);
            const auto is = [&](std::initializer_list<const char*> l) {
                for (const char* t : l)
                    if (gb.type == t) return true;
                return false;
            };
            const bool industrial = is({"industrial", "warehouse", "manufacture", "hangar", "service", "storage_tank",
                                        "transformer_tower", "train_station"});
            const bool small = is({"garage", "garages", "shed", "carport", "hut", "roof", "kiosk", "toilets"});
            const bool sacred = is({"church", "cathedral", "chapel", "religious"});
            const bool shop = is({"retail", "commercial", "supermarket", "office"});
            int floors = geoBuildingFloors(gb);
            bp.floors = floors;
            bp.floorHeight = industrial ? 4.5f : small ? 2.6f : floors >= 3 ? 3.25f : 3.0f;
            bp.frontDir = fp.front;
            bp.seed = fp.seed;
            bp.windows = !small;
            // roof: OSM roof:shape, else by type and size
            bool flat = gb.roofShape == "flat";
            if (gb.roofShape.empty())
                flat = small || floors >= 6 || is({"supermarket"}) || ((industrial || shop) && areaM > 1200.f) ||
                       areaM > 3000.f;
            bp.roof = flat ? RoofType::Flat : RoofType::Hipped;
            bp.roofPitchDeg = sacred ? 55.f : industrial ? 18.f : 36.f + 10.f * brng.nextf();
            // materials: painted plaster, some clinker brick, concrete slabs for high-rises
            static const fuhgl::math::Vec3 paint[8] = {
                {0.93f, 0.88f, 0.76f}, {0.90f, 0.80f, 0.60f}, {0.86f, 0.85f, 0.82f}, {0.95f, 0.90f, 0.70f},
                {0.92f, 0.79f, 0.69f}, {0.95f, 0.94f, 0.91f}, {0.81f, 0.85f, 0.75f}, {0.81f, 0.84f, 0.88f}};
            const float roll = brng.nextf();
            if (floors >= 6) {
                bp.facade = FacadeMaterial::Concrete;
                bp.wallTint = fuhgl::math::Vec3{0.92f, 0.91f, 0.88f} * (0.92f + 0.12f * brng.nextf());
            } else if (sacred) {
                bp.facade = FacadeMaterial::Stone;
                bp.wallTint = {0.95f, 0.93f, 0.88f};
            } else if (industrial ? roll < 0.55f : roll < 0.18f) {
                bp.facade = FacadeMaterial::Brick;
                bp.wallTint = fuhgl::math::Vec3{1.f, 0.97f, 0.93f} * (0.9f + 0.15f * brng.nextf());
            } else if (industrial || small) {
                bp.facade = FacadeMaterial::Concrete;
                bp.wallTint = fuhgl::math::Vec3{0.88f, 0.87f, 0.84f} * (0.9f + 0.12f * brng.nextf());
            } else {
                bp.facade = FacadeMaterial::Plaster;
                bp.wallTint = paint[brng.next() % 8u] * (0.96f + 0.06f * brng.nextf());
            }
            if (flat) bp.roofMaterial = small || industrial ? RoofMaterial::Metal : RoofMaterial::Membrane;
            else if (sacred) bp.roofMaterial = RoofMaterial::Slate;
            else if (industrial) bp.roofMaterial = RoofMaterial::Metal;
            else bp.roofMaterial = brng.nextf() < 0.45f ? RoofMaterial::Slate : RoofMaterial::ClayTiles;
            if (flat && bp.roofMaterial == RoofMaterial::Metal) bp.roofMaterial = RoofMaterial::Membrane;
            bp.roofTint = fuhgl::math::Vec3{1.f, 1.f, 1.f} * (0.86f + 0.2f * brng.nextf());
            bp.trimColor = bp.facade == FacadeMaterial::Plaster ? fuhgl::math::Vec3{0.95f, 0.94f, 0.90f}
                                                                 : fuhgl::math::Vec3{0.80f, 0.79f, 0.76f};
            bp.shopFront = shop || (floors >= 3 && !industrial && brng.nextf() < 0.3f &&
                                    w.roadDistanceAt(c.x, c.y) < 14.f * upm);
            const FootprintBuildingMesh fm = buildFootprintBuilding(bp);
            if (fm.walls.vertexCount() == 0) continue;
            PlacedMesh pm;
            pm.mesh = fm.walls;
            pm.roofMesh = fm.roof;
            pm.detailMesh = fm.details;
            pm.glassMesh = fm.glass;
            pm.roofType = static_cast<int>(fm.pitched ? RoofType::Hipped : RoofType::Flat);
            pm.facade = static_cast<int>(bp.facade);
            pm.roofMaterial = static_cast<int>(bp.roofMaterial);
            pm.position = {c.x, y0, c.y};
            pm.scale = upm;
            w.buildings.push_back(std::move(pm));
            clearGround(fp.ring);
        }
        for (auto& b : w.landmarks) b.position.y = w.heightAt(b.position.x, b.position.z) - 0.1f;
        // no grass under the city plates (the plate covers the terrain; grass would poke through)
        for (const auto& pc : w.cities)
            for (int j = 0; j < g; ++j)
                for (int i = 0; i < g; ++i) {
                    const auto xz = cellPos(i, j);
                    if (std::fabs(xz.x - pc.origin.x) <= pc.halfExtent + 1.f &&
                        std::fabs(xz.y - pc.origin.z) <= pc.halfExtent + 1.f)
                        w.splatmap[(static_cast<std::size_t>(i) + g * j) * 4 + 0] = 0;
                }

        // road geometry last: the ribbons sit on the final terrain (bench + house pads)
        roadGen.buildGeometry(net, rin, roadParams);
        appendMeshData(w.roads, net.roadMesh);
        appendMeshData(w.bridges, net.bridgeMesh);
        for (auto& prop : net.props) {
            bool inside = false; // no lantern/sign inside a house footprint or the city plate
            for (const auto& bl : blockers)
                if (bl.contains(prop.position.x, prop.position.z, 0.f)) { inside = true; break; }
            if (inside) continue;
            PlacedMesh pm;
            pm.mesh = std::move(prop.mesh);
            pm.position = prop.position;
            pm.rotY = prop.rotY;
            w.roadProps.push_back(std::move(pm));
        }
    }

    if (!stages.stage(WorldStage::Settlements)) return;

    // 4. poisson-disk scatter weighted by the splatmap (+ biome density): trees on grass,
    //    rocks on rock/steep; the road mask suppresses vegetation on the roads (weeds at edges)
    const float half = p.worldSize * 0.5f;
    auto biomeAt = [&](float x, float z) -> int {
        if (w.biome.empty()) return -1;
        const float u = std::min(1.f, std::max(0.f, x / w.sizeX + 0.5f)) * (g - 1);
        const float v = std::min(1.f, std::max(0.f, z / w.sizeZ + 0.5f)) * (g - 1);
        return w.biome[static_cast<std::size_t>(u) + g * static_cast<std::size_t>(v)];
    };
    // bilinear sample of the road mask ([0,1], 0 when no roads were generated)
    auto roadMaskAt = [&](float x, float z) -> float {
        if (w.roadMask.empty()) return 0.f;
        const float u = std::min(1.f, std::max(0.f, x / w.sizeX + 0.5f)) * (g - 1);
        const float v = std::min(1.f, std::max(0.f, z / w.sizeZ + 0.5f)) * (g - 1);
        const int x0 = static_cast<int>(u), z0 = static_cast<int>(v);
        const int x1 = std::min(g - 1, x0 + 1), z1 = std::min(g - 1, z0 + 1);
        const float tx = u - x0, tz = v - z0;
        const auto at = [&](int x, int zz) {
            return w.roadMask[static_cast<std::size_t>(x) + g * zz];
        };
        return (at(x0, z0) * (1.f - tx) + at(x1, z0) * tx) * (1.f - tz) +
               (at(x0, z1) * (1.f - tx) + at(x1, z1) * tx) * tz;
    };
    auto blocked = [&](float x, float z, float margin) {
        for (const auto& b : blockers)
            if (b.contains(x, z, margin)) return true;
        return false;
    };
    // geo import: any of the 4 cells around (x, z) is OSM river / lake water
    auto geoWet = [&](float x, float z) {
        if (w.waterMask.empty()) return false;
        const float u = std::min(1.f, std::max(0.f, x / w.sizeX + 0.5f)) * (g - 1);
        const float v = std::min(1.f, std::max(0.f, z / w.sizeZ + 0.5f)) * (g - 1);
        const int i0 = static_cast<int>(u), j0 = static_cast<int>(v);
        for (int dj = 0; dj <= 1; ++dj)
            for (int di = 0; di <= 1; ++di) {
                const int i = std::min(g - 1, i0 + di), j = std::min(g - 1, j0 + dj);
                if (w.waterMask[static_cast<std::size_t>(i) + g * static_cast<std::size_t>(j)]) return true;
            }
        return false;
    };
    auto grassWeight = [&](float x, float z) {
        if (w.heightAt(x, z) < w.waterLevelWorld + 0.3f) return 0.f;
        if (geoWet(x, z)) return 0.f;
        const float u = std::min(1.f, std::max(0.f, x / w.sizeX + 0.5f)) * (g - 1);
        const float v = std::min(1.f, std::max(0.f, z / w.sizeZ + 0.5f)) * (g - 1);
        const std::size_t idx = (static_cast<std::size_t>(u) + g * static_cast<std::size_t>(v)) * 4;
        const float grass = w.splatmap[idx + 0] / 255.f;
        const float rock = w.splatmap[idx + 1] / 255.f;
        float wgt = grass * (1.f - rock);
        const float road = roadMaskAt(x, z);
        if (road >= GeneratedWorld::kVegetationRoadMaskLimit) return 0.f; // never on the road
        wgt *= 1.f - road; // ... and thinning out towards the frayed road edge
        if (blocked(x, z, 1.2f)) return 0.f; // ... and off house pads / city plates
        const int b = biomeAt(x, z); // biome density: deserts/tundra/snow/rock are sparse
        if (b == static_cast<int>(Biome::Desert)) wgt *= 0.12f;
        else if (b == static_cast<int>(Biome::Tundra)) wgt *= 0.45f;
        else if (b == static_cast<int>(Biome::Snow) || b == static_cast<int>(Biome::Rock)) wgt *= 0.05f;
        return wgt;
    };
    // geo import: OSM land use sets how wooded a place is (trees: forest >> scrub > unmapped >
    // gardens of built-up areas > meadows/fields; bushes: scrub and forest understory)
    auto landuseAt = [&](float x, float z) -> GeoLanduse {
        if (w.landuse.empty()) return GeoLanduse::None;
        const float u = std::min(1.f, std::max(0.f, x / w.sizeX + 0.5f)) * (g - 1);
        const float v = std::min(1.f, std::max(0.f, z / w.sizeZ + 0.5f)) * (g - 1);
        return static_cast<GeoLanduse>(w.landuse[static_cast<std::size_t>(u + 0.5f) + g * static_cast<std::size_t>(v + 0.5f)]);
    };
    auto treeWeight = [&](float x, float z) {
        const float wgt = grassWeight(x, z);
        if (w.landuse.empty() || wgt <= 0.f) return wgt;
        switch (landuseAt(x, z)) {
        case GeoLanduse::Forest: return wgt;
        case GeoLanduse::Scrub: return wgt * 0.45f;
        case GeoLanduse::Built: return wgt * 0.3f;
        case GeoLanduse::Meadow: return wgt * 0.12f;
        case GeoLanduse::Farmland: return wgt * 0.02f;
        case GeoLanduse::Wetland: return wgt * 0.15f;
        case GeoLanduse::Rock:
        case GeoLanduse::Glacier: return 0.f;
        default: return wgt * 0.35f;
        }
    };
    auto rockWeight = [&](float x, float z) {
        const float u = std::min(1.f, std::max(0.f, x / w.sizeX + 0.5f)) * (g - 1);
        const float v = std::min(1.f, std::max(0.f, z / w.sizeZ + 0.5f)) * (g - 1);
        const std::size_t idx = (static_cast<std::size_t>(u) + g * static_cast<std::size_t>(v)) * 4;
        if (blocked(x, z, 1.f)) return 0.f;
        if (geoWet(x, z)) return 0.f;
        const float road = roadMaskAt(x, z);
        if (road >= GeneratedWorld::kVegetationRoadMaskLimit) return 0.f; // never on the road
        return w.splatmap[idx + 1] / 255.f * (1.f - road);
    };
    // bushes additionally grow as weeds (Unkraut) at the frayed road edges
    // --- G37 ecophysiological vegetation: ONE environment vector per plant site drives the
    //     life form, species family, crown architecture, leaf morphology and colors. The inputs
    //     come from the world itself (no per-plant dice): climate maps (temperature/humidity),
    //     the world's prevailing wind (WorldGenParams::wind, same field the app's shaders use)
    //     + exposure from slope/altitude, the LOCAL stand density (neighbours of the scatter),
    //     water proximity (willows / palms at the shore) and canopy shade (understory shrubs).
    const fuhgl::math::Vec3 worldWind = [&] {
        fuhgl::math::Vec3 wd{p.wind.baseDir.x, 0.f, p.wind.baseDir.z};
        return fuhgl::math::length(wd) > 1e-4f ? fuhgl::math::normalize(wd) : fuhgl::math::Vec3{1.f, 0.f, 0.f};
    }();
    auto ecoAt = [&](float x, float z) {
        EcoEnvironment eco;
        const float u = std::min(1.f, std::max(0.f, x / w.sizeX + 0.5f)) * (g - 1);
        const float v = std::min(1.f, std::max(0.f, z / w.sizeZ + 0.5f)) * (g - 1);
        const std::size_t idx = static_cast<std::size_t>(u) + g * static_cast<std::size_t>(v);
        eco.temperature = w.temperature.empty() ? 0.6f : w.temperature[idx];
        eco.humidity = w.humidity.empty() ? 0.5f : w.humidity[idx];
        const float hRel = w.heightAt(x, z) / std::max(1e-3f, w.heightScale);
        eco.windExposure = std::min(1.f, std::max(0.f, slopeMap[idx] * 1.8f + std::max(0.f, hRel - 0.6f) * 2.0f));
        eco.windDir = worldWind;
        eco.season = std::min(1.f, std::max(0.f, p.season));
        // water within ~6 / 12 m (8 directions)
        float wp = 0.f;
        if (w.waterLevelWorld > 0.f)
            for (int k = 0; k < 8 && wp < 1.f; ++k) {
                const float a = k * fuhgl::math::kPi * 0.25f;
                if (w.heightAt(x + dmath::cos(a) * 6.f, z + dmath::sin(a) * 6.f) < w.waterLevelWorld) wp = 1.f;
                else if (w.heightAt(x + dmath::cos(a) * 12.f, z + dmath::sin(a) * 12.f) < w.waterLevelWorld) wp = std::max(wp, 0.5f);
            }
        eco.waterProximity = wp;
        return eco;
    };
    // bushes: grassland + forest edges / understory (near trees) + weeds at the road rim
    auto bushWeight = [&](float x, float z) {
        float wgt = grassWeight(x, z);
        if (!w.landuse.empty() && wgt > 0.f) {
            switch (landuseAt(x, z)) {
            case GeoLanduse::Scrub: break;
            case GeoLanduse::Forest: wgt *= 0.6f; break;
            case GeoLanduse::Built: wgt *= 0.4f; break; // garden hedges and shrubs
            case GeoLanduse::Meadow: wgt *= 0.15f; break;
            case GeoLanduse::Farmland: wgt *= 0.05f; break;
            default: wgt *= 0.5f; break;
            }
        }
        const float m = roadMaskAt(x, z);
        if (m > 0.02f && m < 0.55f && !blocked(x, z, 0.6f)) wgt += 0.20f;
        if (wgt > 0.f) {
            float nearest = 1e9f;
            for (const auto& t : w.trees)
                nearest = std::min(nearest, dmath::hypot(t.position.x - x, t.position.z - z));
            if (nearest < 1.6f) return 0.f;                         // not inside a trunk
            if (nearest < 9.f) wgt = std::min(1.f, wgt * 1.6f + 0.1f); // forest edge / understory
        }
        return wgt;
    };
    VegetationGenerator vegGen;
    // C3b: prototype pools — one mesh per (habit, ecology bucket, seed variant), reused by every
    // placement in that bucket; the size difference goes into PlacedMesh::scale
    std::map<std::uint64_t, std::pair<int, float>> protoOf; // key -> (prototype index, baked scale)
    auto bucket = [](float v, int n) { return std::min(n - 1, std::max(0, static_cast<int>(v * static_cast<float>(n)))); };
    // phase 11b: placement + parameters stay sequential (same RNG stream), the meshes are
    // collected as jobs and generated in parallel after the scatter (VegetationGenerator is
    // stateless) — each job owns its output slot, so the result does not depend on scheduling
    struct VegJob {
        VegetationParams vp;
        std::vector<PlacedMesh>* list = nullptr; ///< unique mesh: list[index].mesh
        std::size_t index = 0;                   ///< (prototype: index into vegetationPrototypes)
    };
    std::vector<VegJob> vegJobs;
    auto placeVegetation = [&](PlacedMesh& pm, const VegetationParams& vp, std::uint64_t key,
                               std::vector<PlacedMesh>& list) {
        if (p.vegetationVariants <= 0) {
            vegJobs.push_back({vp, &list, list.size()}); // pm becomes list[list.size()]
            return;
        }
        auto it = protoOf.find(key);
        if (it == protoOf.end()) {
            w.vegetationPrototypes.emplace_back(); // filled by the job
            w.vegetationNeedles.push_back(deriveGrowthForm(vp.eco, vp.habit).leaf == LeafMorphology::Needle);
            vegJobs.push_back({vp, nullptr, w.vegetationPrototypes.size() - 1});
            it = protoOf.emplace(key, std::make_pair(static_cast<int>(w.vegetationPrototypes.size()) - 1,
                                                     std::max(vp.scale, 1e-3f))).first;
        }
        pm.prototype = it->second.first;
        pm.scale = std::max(vp.scale, 1e-3f) / it->second.second; // relative to the baked size
    };
    {
        const auto treePts = poissonScatter(half, p.treeMinDist, p.treeCount, treeWeight, rng);
        // local stand density: neighbours within 3x the min spacing (open meadow tree ~0,
        // closed forest ~1) — drives self-pruning, crown base and crown width per tree
        const float nr = p.treeMinDist * 3.f;
        for (std::size_t ti = 0; ti < treePts.size(); ++ti) {
            const auto& s = treePts[ti];
            int nb = 0;
            for (const auto& o : treePts)
                if (dmath::hypot(o.x - s.x, o.y - s.y) < nr) ++nb;
            const std::uint32_t treeSeed = p.seed ^ (rng.next() * 2654435761u);
            const float rotYDraw = rng.nextf();
            Rng local(treeSeed);
            EcoEnvironment eco = ecoAt(s.x, s.y);
            eco.standDensity = std::min(1.f, std::max(0.f, (nb - 1) / 6.f));
            eco.seed = treeSeed;
            // whole groups of spruces, not single ones between oaks: a slow noise decides with the dice
            const bool conifer = p.coniferShare > 0.f && 0.65f * noise.value2(s.x * 0.021f + 41.7f, s.y * 0.021f + 8.3f) +
                                 0.35f * static_cast<float>((treeSeed >> 7) & 1023u) / 1023.f < p.coniferShare * 0.5f + 0.25f;
            if (conifer) eco.temperature = std::min(eco.temperature, 0.24f);
            VegetationParams vp = VegetationGenerator::randomParams(eco, eco.seed, PlantHabit::Tree);
            vp.scale = (0.6f + 0.5f * local.nextf()) * (conifer ? 1.8f : 1.f);
            // world-scale trees: fewer attractors/nodes keep the mesh budget sane
            vp.sca.attractors = 600 + static_cast<int>(local.nextf() * 300.f);
            vp.sca.maxNodes = 1200;
            vp.sca.maxIterations = 34;
            PlacedMesh pm;
            pm.scale = 1.f; // scale is already baked into the generated mesh
            const std::uint64_t key = (0ull << 60) | (static_cast<std::uint64_t>(bucket(eco.temperature, 3)) << 40) |
                                      (static_cast<std::uint64_t>(bucket(eco.humidity, 3)) << 32) |
                                      (static_cast<std::uint64_t>(bucket(eco.standDensity, 2)) << 24) |
                                      (p.vegetationVariants > 0 ? treeSeed % static_cast<std::uint32_t>(p.vegetationVariants) : 0u);
            placeVegetation(pm, vp, key, w.trees);
            pm.position = {s.x, w.heightAt(s.x, s.y), s.y};
            pm.rotY = rotYDraw * 2.f * fuhgl::math::kPi;
            w.trees.push_back(std::move(pm));
        }
    }
    for (const auto& s : poissonScatter(half, p.treeMinDist * 0.5f, p.bushCount, bushWeight, rng)) {
        const std::uint32_t bushSeed = p.seed ^ (rng.next() * 40503u);
        const float rotYDraw = rng.nextf();
        EcoEnvironment eco = ecoAt(s.x, s.y);
        float nearest = 1e9f;
        for (const auto& t : w.trees)
            nearest = std::min(nearest, dmath::hypot(t.position.x - s.x, t.position.z - s.y));
        eco.shade = std::max(0.f, 1.f - nearest / 6.f); // under / beside a crown
        eco.seed = bushSeed;
        const VegetationParams vp = VegetationGenerator::randomParams(eco, bushSeed, PlantHabit::Shrub);
        PlacedMesh pm;
        pm.scale = 1.f;
        const std::uint64_t key = (1ull << 60) | (static_cast<std::uint64_t>(bucket(eco.temperature, 3)) << 40) |
                                  (static_cast<std::uint64_t>(bucket(eco.humidity, 3)) << 32) |
                                  (static_cast<std::uint64_t>(bucket(eco.shade, 2)) << 24) |
                                  (p.vegetationVariants > 0 ? bushSeed % static_cast<std::uint32_t>(p.vegetationVariants) : 0u);
        placeVegetation(pm, vp, key, w.bushes);
        pm.position = {s.x, w.heightAt(s.x, s.y), s.y};
        pm.rotY = rotYDraw * 2.f * fuhgl::math::kPi;
        w.bushes.push_back(std::move(pm));
    }
    {
        // phase 11b: generate the collected vegetation meshes in parallel
        std::vector<fuhgl::render::MeshData> meshes(vegJobs.size());
        for (auto& job : vegJobs) job.vp.smoothLimbs = p.smoothLimbs;
        std::atomic<std::size_t> next{0};
        auto work = [&]() {
            for (std::size_t j = next++; j < vegJobs.size(); j = next++) {
                const VegetationMesh vm = vegGen.generate(vegJobs[j].vp);
                meshes[j] = vm.branches;
                appendMeshData(meshes[j], vm.leaves); // one vertex-colored mesh per plant
            }
        };
        const unsigned hw = hardwareThreads();
        const unsigned threads = std::min<unsigned>(
            p.workerThreads > 0 ? usableThreads(static_cast<unsigned>(p.workerThreads)) : std::min(hw, 8u),
            static_cast<unsigned>(std::max<std::size_t>(vegJobs.size(), 1)));
        std::vector<std::thread> pool;
        for (unsigned t = 1; t < threads; ++t) pool.emplace_back(work);
        work(); // the calling thread helps
        for (std::thread& th : pool) th.join();
        for (std::size_t j = 0; j < vegJobs.size(); ++j) {
            if (vegJobs[j].list) (*vegJobs[j].list)[vegJobs[j].index].mesh = std::move(meshes[j]);
            else w.vegetationPrototypes[vegJobs[j].index] = std::move(meshes[j]);
        }
    }
    for (const auto& s : poissonScatter(half, p.treeMinDist * 0.8f, p.rockCount, rockWeight, rng)) {
        PlacedMesh pm;
        pm.mesh = uvSphereData(1.f, 7, {0.45f, 0.44f, 0.42f});
        pm.position = {s.x, w.heightAt(s.x, s.y) + 0.1f, s.y};
        pm.rotY = rng.nextf() * 2.f * fuhgl::math::kPi;
        pm.scale = 0.4f + 1.2f * rng.nextf();
        w.rocks.push_back(std::move(pm));
    }

    if (!stages.stage(WorldStage::Vegetation)) return;

    // 5. ambient life (G39): causal clutter scatter reads slope/flow/humidity/biome/road
    //    mask/trees/buildings; life zones are derived from the same maps (lake -> birds,
    //    strongest river -> fish, meadow -> insects, wet forest -> fireflies, dominant
    //    biome -> ambient particles). The shared wind field is echoed for the app shader.
    w.windParams = p.wind;
    if (p.clutterCount > 0 && g >= 3) {
        ClutterInput cin;
        cin.heightmap = &w.heightmap;
        cin.gridW = g;
        cin.gridH = g;
        cin.sizeX = p.worldSize;
        cin.sizeZ = p.worldSize;
        cin.heightScale = w.heightScale;
        cin.waterLevel = waterN;
        cin.flow = &w.flowmap;
        cin.humidity = w.humidity.empty() ? nullptr : &w.humidity;
        cin.biome = w.biome.empty() ? nullptr : &w.biome;
        cin.roadMask = w.roadMask.empty() ? nullptr : &w.roadMask;
        for (const auto& t : w.trees) cin.treeSpots.push_back({t.position.x, t.position.z});
        cin.treeRadii.assign(w.trees.size(), 3.2f);
        for (const auto& b : w.buildings) cin.buildingSpots.push_back({b.position.x, b.position.z});
        ClutterGenParams cgp = p.clutterParams;
        cgp.maxItems = p.clutterCount;
        cgp.seed = p.seed ^ 0xC17u;
        ClutterGenerator cg;
        w.clutter = cg.generate(cin, cgp);
        // nothing grows/lies inside a house or on a city plate (rubble at the walls is fine)
        w.clutter.erase(std::remove_if(w.clutter.begin(), w.clutter.end(),
                                       [&](const ClutterItem& it) {
                                           return blocked(it.position.x, it.position.z, -0.8f);
                                       }),
                        w.clutter.end());
    }
    if (p.lifeZones) {
        const std::size_t n = static_cast<std::size_t>(g) * g;
        auto cellWorld2 = [&](int i, int j) {
            return fuhgl::math::Vec2{(static_cast<float>(i) / (g - 1) - 0.5f) * p.worldSize,
                                     (static_cast<float>(j) / (g - 1) - 0.5f) * p.worldSize};
        };
        // bird flock over the biggest water body (lake centroid inside the central basin)
        if (waterN > 0.f) {
            double sx = 0, sz = 0;
            int cnt = 0;
            const float searchR = p.worldSize * 0.45f;
            for (int j = 0; j < g; ++j)
                for (int i = 0; i < g; ++i) {
                    if (w.heightmap[static_cast<std::size_t>(i) + g * j] >= waterN) continue;
                    const auto xy = cellWorld2(i, j);
                    if (dmath::hypot(xy.x, xy.y) > searchR) continue;
                    sx += xy.x;
                    sz += xy.y;
                    ++cnt;
                }
            if (cnt > 0) {
                LifeZone z;
                z.kind = LifeZone::Kind::BirdFlock;
                z.center = {static_cast<float>(sx / cnt), w.waterLevelWorld + 9.f,
                            static_cast<float>(sz / cnt)};
                z.radius = 26.f;
                z.count = 24;
                z.biome = 0; // ocean
                w.lifeZones.push_back(z);
            }
        }
        // fish school in the strongest river channel (max flow below the water level)
        {
            float bestFlow = 0.f;
            int bi = -1, bj = -1;
            for (int j = 1; j < g - 1; ++j)
                for (int i = 1; i < g - 1; ++i) {
                    const std::size_t idx = static_cast<std::size_t>(i) + g * j;
                    if (w.heightmap[idx] >= waterN) continue;
                    if (w.flowmap[idx] > bestFlow) { bestFlow = w.flowmap[idx]; bi = i; bj = j; }
                }
            if (bi >= 0 && bestFlow > 0.3f) {
                const auto xy = cellWorld2(bi, bj);
                LifeZone z;
                z.kind = LifeZone::Kind::FishSchool;
                z.center = {xy.x, std::max(0.5f, w.waterLevelWorld - 0.6f), xy.y};
                z.radius = 5.f;
                z.count = 40;
                w.lifeZones.push_back(z);
            }
        }
        // insect swarm + fireflies + ambient particles: pick representative land cells
        auto pickCell = [&](auto pred, float minH) -> int {
            int best = -1;
            float bestScore = -1.f;
            for (int j = 1; j < g - 1; ++j)
                for (int i = 1; i < g - 1; ++i) {
                    const std::size_t idx = static_cast<std::size_t>(i) + g * j;
                    if (w.heightmap[idx] < waterN + minH) continue;
                    if (!pred(idx)) continue;
                    const float score = w.humidity.empty() ? w.heightmap[idx]
                                                           : w.humidity[idx] * 0.5f + w.heightmap[idx] * 0.5f;
                    if (score > bestScore) { bestScore = score; best = static_cast<int>(idx); }
                }
            return best;
        };
        // scored picker for the ground-level critters: flat, low, open land away from houses
        // (a butterfly meadow is not a snowy ridge next to a wall)
        auto slopeAt = [&](int i, int j) {
            const float dx = w.heightmap[static_cast<std::size_t>(i + 1) + g * j] -
                             w.heightmap[static_cast<std::size_t>(i - 1) + g * j];
            const float dz = w.heightmap[static_cast<std::size_t>(i) + g * (j + 1)] -
                             w.heightmap[static_cast<std::size_t>(i) + g * (j - 1)];
            return std::sqrt(dx * dx + dz * dz) * 0.5f * (g - 1);
        };
        auto nearestBuilding = [&](const fuhgl::math::Vec2& xy) {
            float best = 1e9f;
            for (const auto& b : w.buildings)
                best = std::min(best, dmath::hypot(b.position.x - xy.x, b.position.z - xy.y));
            return best;
        };
        auto pickScored = [&](auto score, int excludeIdx, float excludeR) -> int {
            int best = -1;
            float bestScore = -1e9f;
            for (int j = 2; j < g - 2; j += 1)
                for (int i = 2; i < g - 2; i += 1) {
                    const std::size_t idx = static_cast<std::size_t>(i) + g * j;
                    if (w.heightmap[idx] < waterN + 0.03f) continue;
                    const auto xy = cellWorld2(i, j);
                    if (dmath::hypot(xy.x, xy.y) > p.worldSize * 0.42f) continue; // not at the rim
                    if (excludeIdx >= 0) {
                        const auto ex = cellWorld2(excludeIdx % g, excludeIdx / g);
                        if (dmath::hypot(xy.x - ex.x, xy.y - ex.y) < excludeR) continue;
                    }
                    if (nearestBuilding(xy) < 14.f) continue;
                    const float sc = score(idx, i, j);
                    if (sc > bestScore) { bestScore = sc; best = static_cast<int>(idx); }
                }
            return best;
        };
        const auto biomeIs = [&](std::size_t idx, Biome b) {
            return !w.biome.empty() && w.biome[idx] == static_cast<unsigned char>(b);
        };
        const int meadowIdx = pickScored([&](std::size_t idx, int i, int j) {
            const float h = w.heightmap[idx];
            const float hum = w.humidity.empty() ? 0.5f : w.humidity[idx];
            float sc = biomeIs(idx, Biome::Grassland) ? 1.f : biomeIs(idx, Biome::Forest) ? 0.4f
                                                      : w.biome.empty() ? 0.6f : -2.f;
            sc -= std::fabs(h - (waterN + 0.12f)) * 4.f; // low meadows near water
            sc -= slopeAt(i, j) * 1.5f;                  // flat
            sc += 0.3f * (1.f - std::fabs(hum - 0.55f) * 2.f);
            return sc;
        }, -1, 0.f);
        if (meadowIdx >= 0) {
            const int i = meadowIdx % g, j = meadowIdx / g;
            const auto xy = cellWorld2(i, j);
            LifeZone z;
            z.kind = LifeZone::Kind::InsectSwarm;
            z.center = {xy.x, w.heightAt(xy.x, xy.y) + 1.5f, xy.y};
            z.radius = 8.f;
            z.count = 40;
            z.biome = w.biome.empty() ? -1 : w.biome[meadowIdx];
            w.lifeZones.push_back(z);
            // the meadow air: pollen (humid) or drifting leaves around the butterflies
            LifeZone a;
            a.kind = LifeZone::Kind::AmbientParticles;
            a.center = {xy.x, w.heightAt(xy.x, xy.y), xy.y};
            a.radius = 20.f;
            a.count = 80;
            a.biome = z.biome;
            a.ambientKind = static_cast<int>(ambientKindFor(z.biome, w.humidity.empty() ? 0.6f : w.humidity[meadowIdx]));
            w.lifeZones.push_back(a);
        }
        // fireflies: the wettest low forest edge, not the same spot as the butterflies
        const int wetIdx = pickScored([&](std::size_t idx, int i, int j) {
            if (!(biomeIs(idx, Biome::Forest) || biomeIs(idx, Biome::Jungle))) return -1e9f;
            const float hum = w.humidity.empty() ? 0.5f : w.humidity[idx];
            return hum * 2.f - (w.heightmap[idx] - waterN) * 3.f - slopeAt(i, j);
        }, meadowIdx, 20.f);
        if (wetIdx >= 0) {
            const int i = wetIdx % g, j = wetIdx / g;
            const auto xy = cellWorld2(i, j);
            LifeZone z;
            z.kind = LifeZone::Kind::Fireflies;
            z.center = {xy.x, w.heightAt(xy.x, xy.y) + 1.2f, xy.y};
            z.radius = 10.f;
            z.count = 30;
            z.biome = w.biome.empty() ? -1 : w.biome[wetIdx];
            w.lifeZones.push_back(z);
        }
        // second bird flock: swallows circling over the most important settlement
        if (!w.settlements.empty()) {
            const Settlement* top = &w.settlements.front();
            for (const auto& st : w.settlements)
                if (st.importance > top->importance) top = &st;
            LifeZone z;
            z.kind = LifeZone::Kind::BirdFlock;
            z.center = {top->center.x, w.heightAt(top->center.x, top->center.y) + 14.f, top->center.y};
            z.radius = 18.f;
            z.count = 16;
            z.biome = w.biome.empty() ? -1 : w.biome[static_cast<std::size_t>(
                std::clamp(static_cast<int>((top->center.x / p.worldSize + 0.5f) * (g - 1) + 0.5f), 0, g - 1) +
                g * std::clamp(static_cast<int>((top->center.y / p.worldSize + 0.5f) * (g - 1) + 0.5f), 0, g - 1))];
            w.lifeZones.push_back(z);
        }
        // ambient particles for the dominant extreme biome: snow on ridges, sand in desert,
        // leaves in forest, pollen over grassland
        int ambIdx = -1;
        for (int j = 1; j < g - 1 && ambIdx < 0; ++j)
            for (int i = 1; i < g - 1; ++i) {
                const std::size_t idx = static_cast<std::size_t>(i) + g * j;
                if (!w.biome.empty() && w.biome[idx] == static_cast<unsigned char>(Biome::Snow) &&
                    w.heightmap[idx] > 0.72f) { ambIdx = static_cast<int>(idx); break; }
            }
        if (ambIdx < 0)
            ambIdx = pickCell([&](std::size_t idx) {
                return !w.biome.empty() && (w.biome[idx] == static_cast<unsigned char>(Biome::Desert) ||
                                            w.biome[idx] == static_cast<unsigned char>(Biome::Forest) ||
                                            w.biome[idx] == static_cast<unsigned char>(Biome::Grassland));
            }, 0.05f);
        if (ambIdx >= 0) {
            const int i = ambIdx % g, j = ambIdx / g;
            const auto xy = cellWorld2(i, j);
            const int b = w.biome.empty() ? -1 : w.biome[ambIdx];
            const float hum = w.humidity.empty() ? 0.5f : w.humidity[ambIdx];
            LifeZone z;
            z.kind = LifeZone::Kind::AmbientParticles;
            z.center = {xy.x, w.heightAt(xy.x, xy.y), xy.y};
            z.radius = 28.f;
            z.count = 120;
            z.biome = b;
            z.ambientKind = static_cast<int>(ambientKindFor(b, hum));
            w.lifeZones.push_back(z);
        }
        (void)n;
    }
    stages.stage(WorldStage::Life);
}
/// @brief City stage 1: WFC solve over makeCityTiles() (+ connectivity repair) into w.cells.
void solveCityLayout(const WorldGenParams& p, GeneratedWorld& w) {
    const int gw = std::max(2, p.cityGrid);
    Wfc wfc(gw, gw, "s"); // border tag "s": the ring closes with blocks/sidewalk edges
    w.tiles = makeCityTiles();
    if (!p.allowPathCuts) {
        // paths/parks (plaza tiles) must not interrupt the road network: drop them, green
        // spaces still come from parkFraction block cells
        w.tiles.erase(std::remove_if(w.tiles.begin(), w.tiles.end(),
                                     [](const WfcTile& t) { return t.name == "plaza"; }),
                      w.tiles.end());
    }
    for (const auto& t : w.tiles) wfc.addTile(t);
    w.roadSurface = p.roadSurface;
    w.wetRoads = p.wetRoads;
    w.cells = wfc.solve(p.seed, p.maxBacktracks);
    if (!p.allowPathCuts)
        repairRoadConnectivity(w.cells, w.tiles, gw, gw); // streets stay one uninterrupted network
    w.cityW = gw;
    w.cityH = gw;
    w.cityCellSize = p.cellSize;
}

/// @brief True when the (rotated) tile of `c` has an "r" edge towards `dir`.
bool cellHasRoad(const WfcCell& c, const std::vector<WfcTile>& tiles, int dir) {
    if (c.tile < 0) return false;
    return wfcRotatedTags(tiles[static_cast<std::size_t>(c.tile)], c.rot)[static_cast<std::size_t>(dir)] == "r";
}

bool isRoadCell(const WfcCell& c, const std::vector<WfcTile>& tiles) {
    for (int d = 0; d < 4; ++d)
        if (cellHasRoad(c, tiles, d)) return true;
    return false;
}

/// @brief City stage 2: meshes + houses from the solved cells. Houses face an adjacent street
/// (front door = local +z turned towards the road neighbor); `gateCells` get a road apron
/// that reaches half a cell beyond the plate edge, so the landscape road connects seamlessly.
void buildCityMeshes(const WorldGenParams& p, GeneratedWorld& w, const CityClimate* climate,
                     const std::vector<int>& gateCells) {
    HouseGenerator houseGen;
    VegetationGenerator vegGen;
    std::map<std::array<int, 11>, int> housePool; // C5: quantized house key -> w.housePrototypes index
    const int gw = w.cityW;
    const float size = gw * p.cellSize;
    w.cityGround = fuhgl::render::shapes::boxData({size * 0.5f, 0.1f, size * 0.5f}, {0.32f, 0.33f, 0.35f});
    shiftY(w.cityGround, -0.1f); // plate top at y = 0

    Noise noise(p.seed ^ 0xC17u);
    Rng rng(p.seed ^ 0xB05u);
    const int dirX[4] = {1, 0, -1, 0}, dirZ[4] = {0, 1, 0, -1};
    // civic buildings (church / temple / market hall / manor / school ...): the era's list,
    // most important first, on interior "block" cells ordered by distance to the centre and
    // kept at least two cells apart (the main one at the centre, the others spread out)
    std::vector<std::pair<int, CivicKind>> civic;
    if (p.civicBuildings && gw >= 5) {
        std::vector<std::pair<float, int>> cand;
        for (int z = 1; z + 1 < gw; ++z)
            for (int x = 1; x + 1 < gw; ++x) {
                const WfcCell& c = w.cells[static_cast<std::size_t>(x) + gw * z];
                if (c.tile < 0 || w.tiles[c.tile].name != "block") continue;
                cand.push_back({dmath::hypot(x - (gw - 1) * 0.5f, z - (gw - 1) * 0.5f) + 1e-4f * (x + gw * z), x + gw * z});
            }
        std::sort(cand.begin(), cand.end());
        const std::vector<CivicKind> kinds = eraCivicBuildings(p.era);
        for (const auto& cd : cand) {
            if (civic.size() >= kinds.size()) break;
            bool spaced = true;
            for (const auto& cv : civic)
                spaced &= std::max(std::abs(cv.first % gw - cd.second % gw), std::abs(cv.first / gw - cd.second / gw)) >= 2;
            if (spaced) civic.push_back({cd.second, kinds[civic.size()]});
        }
    }
    auto civicAt = [&](int ci) -> const std::pair<int, CivicKind>* {
        for (const auto& cv : civic)
            if (cv.first == ci) return &cv;
        return nullptr;
    };
    for (int z = 0; z < gw; ++z)
        for (int x = 0; x < gw; ++x) {
            const WfcCell& c = w.cells[static_cast<std::size_t>(x) + gw * z];
            const float wx = (x - (gw - 1) * 0.5f) * p.cellSize;
            const float wz = (z - (gw - 1) * 0.5f) * p.cellSize;
            if (c.tile < 0) continue; // unsolved cell stays plain ground
            const std::string& name = w.tiles[c.tile].name;
            const fuhgl::math::Mat4 place = fuhgl::math::translate({wx, 0.f, wz});
            // interior block cells become parks with probability parkFraction (guarantees
            // green spaces even when the WFC layout contains no plaza tiles)
            const bool isPark = name == "plaza" ||
                                (name == "block" && x > 0 && z > 0 && x + 1 < gw && z + 1 < gw &&
                                 rng.nextf() < (p.era == Era::Medieval ? std::max(p.parkFraction, 0.2f)
                                                                       : p.parkFraction));
            if (const auto* cv = civicAt(x + gw * z)) {
                // era landmark on a paved lot, facing the first adjacent street
                fuhgl::render::MeshData lot =
                    fuhgl::render::shapes::boxData({p.cellSize * 0.48f, 0.03f, p.cellSize * 0.48f},
                                                   p.era == Era::Antique ? fuhgl::math::Vec3{0.74f, 0.71f, 0.64f}
                                                                         : fuhgl::math::Vec3{0.46f, 0.44f, 0.40f});
                shiftY(lot, 0.03f);
                appendTransformed(w.pavements, lot, place);
                const LandmarkMesh lm =
                    makeCivicBuilding(cv->second, p.era, p.cellSize * 0.92f, p.seed ^ 0x1A2Du ^ static_cast<unsigned>(cv->first));
                PlacedMesh pm;
                pm.mesh = lm.walls;
                pm.roofMesh = lm.roof;
                pm.detailMesh = lm.details;
                pm.interiorMesh = lm.interior;
                pm.facade = static_cast<int>(FacadeMaterial::Stone);
                pm.roofMaterial = static_cast<int>(p.era == Era::Antique ? RoofMaterial::ClayTiles : RoofMaterial::Slate);
                pm.roofType = static_cast<int>(cv->second); // CivicKind (introspection)
                pm.position = {wx, 0.06f, wz};
                for (int d = 0; d < 4; ++d) {
                    const int nx = x + dirX[d], nz = z + dirZ[d];
                    if (nx < 0 || nz < 0 || nx >= gw || nz >= gw) continue;
                    if (!isRoadCell(w.cells[static_cast<std::size_t>(nx) + gw * nz], w.tiles)) continue;
                    pm.rotY = dmath::atan2(static_cast<float>(dirX[d]), static_cast<float>(dirZ[d]));
                    break;
                }
                w.landmarks.push_back(std::move(pm));
                continue;
            }
            if (isPark) {
                ++w.parkCellCount;
                fuhgl::render::MeshData lawn =
                    fuhgl::render::shapes::boxData({p.cellSize * 0.46f, 0.02f, p.cellSize * 0.46f},
                                                   {0.16f, 0.42f, 0.16f});
                shiftY(lawn, 0.04f);
                appendTransformed(w.pavements, lawn, place);
                for (int b = 0; b < p.parkBushesPerPlaza; ++b) {
                    PlantParams pp;
                    pp.kind = PlantKind::Bush;
                    pp.seed = p.seed ^ rng.next();
                    pp.scale = 0.5f + 0.5f * rng.nextf();
                    // park shrubs from the G37 vegetation system (site climate; open park
                    // light, sheltered between the blocks)
                    EcoEnvironment eco;
                    eco.temperature = climate ? climate->temperature : 0.55f;
                    eco.humidity = climate ? climate->humidity : 0.55f;
                    eco.windDir = {1.f, 0.f, 0.25f};
                    eco.seed = pp.seed;
                    const VegetationMesh vm = vegGen.generate(
                        VegetationGenerator::randomParams(eco, pp.seed, PlantHabit::Shrub));
                    PlacedMesh pm;
                    pm.mesh = vm.branches;
                    appendMeshData(pm.mesh, vm.leaves);
                    pm.position = {wx + (rng.nextf() - 0.5f) * p.cellSize * 0.6f, 0.06f,
                                   wz + (rng.nextf() - 0.5f) * p.cellSize * 0.6f};
                    pm.rotY = rng.nextf() * 2.f * fuhgl::math::kPi;
                    (void)rng.nextf(); // keeps the stream of the old scale draw
                    pm.scale = 1.f;    // size comes from the climate-driven growth form
                    w.bushes.push_back(std::move(pm));
                }
            } else if (name == "block") {
                // concrete lot
                fuhgl::render::MeshData lot =
                    fuhgl::render::shapes::boxData({p.cellSize * 0.47f, 0.025f, p.cellSize * 0.47f},
                                                   {0.48f, 0.47f, 0.44f});
                shiftY(lot, 0.025f);
                appendTransformed(w.pavements, lot, place);
                // procedural house on the lot. The BuildingContext drives the architecture
                // rules: climate from latitude + noise, Whittaker biome -> local material,
                // density falls off from the city center (zones), wealth from a noise layer
                const float n = noise.value2(wx * 0.05f + 13.1f, wz * 0.05f + 7.7f); // per-block jitter
                const std::uint32_t houseSeed =
                    p.seed ^ 0x11A5u ^ (static_cast<std::uint32_t>(x) * 73856093u) ^
                    (static_cast<std::uint32_t>(z) * 19349663u);
                const float lat = std::fabs(wz) / (size * 0.5f);
                BuildingContext ctx;
                ctx.era = p.era;
                ctx.temperature = std::min(1.f, std::max(0.f, 1.f - lat * 0.85f +
                    noise.fbm2(wx * 0.008f + 51.3f, wz * 0.008f + 17.9f, 3, Noise::Base::Simplex) * 0.3f));
                ctx.precipitation = std::min(1.f, std::max(0.f,
                    noise.fbm2(wx * 0.013f + 3.7f, wz * 0.013f + 9.2f, 4, Noise::Base::Simplex) * 0.5f + 0.45f));
                ctx.humidity = std::min(1.f, std::max(0.f,
                    noise.fbm2(wx * 0.013f + 7.9f, wz * 0.013f + 3.1f, 4, Noise::Base::Simplex) * 0.5f + 0.5f));
                ctx.biome = static_cast<int>(biomeFromClimate(ctx.temperature, ctx.humidity));
                if (climate) {
                    // embedded city: the site climate of the world maps (+ small per-block
                    // variation), so city houses match the surrounding villages
                    const float jt = noise.value2(wx * 0.11f + 2.3f, wz * 0.11f) - 0.5f;
                    ctx.temperature = std::min(1.f, std::max(0.f, climate->temperature + jt * 0.08f));
                    ctx.humidity = std::min(1.f, std::max(0.f, climate->humidity - jt * 0.08f));
                    ctx.precipitation = std::min(1.f, std::max(0.f, climate->precipitation));
                    ctx.biome = climate->biome >= 0 ? climate->biome
                                                    : static_cast<int>(biomeFromClimate(ctx.temperature, ctx.humidity));
                }
                const float dc = dmath::hypot(wx, wz) / (size * 0.45f);
                ctx.density = std::min(1.f, std::max(0.f, 1.15f - dc +
                    noise.fbm2(wx * 0.02f + 91.7f, wz * 0.02f + 43.1f, 3, Noise::Base::Simplex) * 0.3f));
                ctx.wealth = std::min(1.f, std::max(0.f,
                    noise.fbm2(wx * 0.017f + 31.7f, wz * 0.017f + 11.3f, 3, Noise::Base::Simplex) * 0.7f + 0.45f));
                ctx.soilColor = fuhgl::math::Vec3{0.36f, 0.29f, 0.21f} *
                                (0.85f + 0.3f * noise.value2(wx * 0.09f + 5.5f, wz * 0.09f));
                // zones: an explicit non-default houseStyle wins, otherwise density picks it
                const HouseStyle style =
                    p.houseStyle != HouseStyle::Town ? p.houseStyle
                    : ctx.density < 0.35f ? HouseStyle::Village
                    : ctx.density < 0.65f ? HouseStyle::Town
                                          : HouseStyle::Highrise;
                HouseGenerator::Params hp =
                    HouseGenerator::randomParams(style, p.cellSize, houseSeed, ctx);
                hp.seed = houseSeed;
                hp.width *= (0.8f + 0.4f * n);
                hp.depth *= (0.8f + 0.4f * noise.value2(wz * 0.07f, wx * 0.07f));
                if (p.era == Era::Medieval) {
                    // medieval towns: narrow gabled town houses with yards / alleys between
                    // them instead of block-edge rows filling every lot
                    hp.width = std::min(hp.width, p.cellSize * (0.5f + 0.1f * n));
                    hp.depth = std::min(hp.depth, p.cellSize * 0.66f);
                }
                PlacedMesh pm;
                if (p.cityHouseVariants > 0) {
                    // C5: pooled house. The prototype is built from the QUANTIZED key only (canonical
                    // context + key-derived seed), so it does not depend on which lot asks first.
                    // coarse buckets: footprint rounds DOWN to cellSize/4 (the house never outgrows its
                    // lot), climate/wealth to 3 levels; the style already encodes the density zone
                    const float stepWD = p.cellSize / 4.f;
                    auto qi = [](float v, float step) { return static_cast<int>(std::floor(v / step + 0.5f)); };
                    auto qf = [](float v, float step) { return static_cast<int>(std::floor(v / step)); };
                    const int slot = static_cast<int>(((houseSeed * 2654435761u) >> 8) %
                                                      static_cast<unsigned>(p.cityHouseVariants));
                    const std::array<int, 11> key = {
                        static_cast<int>(style), hp.floors, std::max(1, qf(hp.width, stepWD)),
                        std::max(1, qf(hp.depth, stepWD)), ctx.biome, qi(ctx.wealth, 0.5f),
                        qi(ctx.temperature, 0.5f), qi(ctx.humidity, 0.5f), 0, 0, slot};
                    auto found = housePool.find(key);
                    if (found == housePool.end()) {
                        std::uint32_t ks = p.seed ^ 0x5EEDu;
                        for (int v : key) ks = (ks ^ static_cast<std::uint32_t>(v + 1000)) * 16777619u;
                        BuildingContext qctx;
                        qctx.era = p.era;
                        qctx.biome = ctx.biome;
                        qctx.density = style == HouseStyle::Village ? 0.2f : style == HouseStyle::Town ? 0.5f : 0.85f;
                        qctx.wealth = static_cast<float>(key[5]) * 0.5f;
                        qctx.temperature = static_cast<float>(key[6]) * 0.5f;
                        qctx.humidity = static_cast<float>(key[7]) * 0.5f;
                        qctx.precipitation = std::min(1.f, qctx.humidity * 0.95f);
                        HouseGenerator::Params gp = HouseGenerator::randomParams(style, p.cellSize, ks, qctx);
                        gp.seed = ks;
                        gp.floors = hp.floors;
                        gp.width = static_cast<float>(key[2]) * stepWD;
                        gp.depth = static_cast<float>(key[3]) * stepWD;
                        const HouseMesh hm = houseGen.generate(gp);
                        PlacedMesh proto;
                        proto.mesh = hm.walls;
                        proto.detailMesh = hm.details;
                        proto.roofMesh = hm.roof;
                        proto.glassMesh = hm.glass;
                        proto.interiorMesh = hm.interior;
                        proto.doorMesh = hm.doors;
                        proto.roofType = static_cast<int>(hm.spec.roofType);
                        proto.facade = static_cast<int>(hm.spec.facade);
                        proto.roofMaterial = static_cast<int>(hm.spec.roofMaterial);
                        w.housePrototypes.push_back(std::move(proto));
                        found = housePool.emplace(key, static_cast<int>(w.housePrototypes.size()) - 1).first;
                    }
                    const PlacedMesh& proto = w.housePrototypes[static_cast<std::size_t>(found->second)];
                    pm.housePrototype = found->second;
                    pm.roofType = proto.roofType;
                    pm.facade = proto.facade;
                    pm.roofMaterial = proto.roofMaterial;
                    const float tj = 0.94f + 0.12f * static_cast<float>((houseSeed * 2246822519u) >> 16 & 0xFFu) / 255.f;
                    pm.tint = {tj, tj, tj};
                } else {
                    const HouseMesh hm = houseGen.generate(hp);
                    pm.mesh = hm.walls;
                    pm.detailMesh = hm.details;
                    pm.roofMesh = hm.roof;
                    pm.glassMesh = hm.glass;
                    pm.interiorMesh = hm.interior;
                    pm.doorMesh = hm.doors;
                    pm.roofType = static_cast<int>(hm.spec.roofType);
                    pm.facade = static_cast<int>(hm.spec.facade);
                    pm.roofMaterial = static_cast<int>(hm.spec.roofMaterial);
                }
                pm.position = {wx, 0.05f, wz};
                pm.rotY = -c.rot * fuhgl::math::kPi * 0.5f;
                // street-facing: turn the front door (local +z) towards an adjacent road cell
                // (prefer the neighbor whose road edge points at this lot, then any road)
                {
                    int best = -1, bestScore = 0;
                    for (int d = 0; d < 4; ++d) {
                        const int nx = x + dirX[d], nz = z + dirZ[d];
                        if (nx < 0 || nz < 0 || nx >= gw || nz >= gw) continue;
                        const WfcCell& nc = w.cells[static_cast<std::size_t>(nx) + gw * nz];
                        if (!isRoadCell(nc, w.tiles)) continue;
                        // a street running past the lot (no "r" edge towards it) is the frontage
                        const int score = cellHasRoad(nc, w.tiles, kWfcOpposite[d]) ? 1 : 2;
                        if (score > bestScore) { bestScore = score; best = d; }
                    }
                    if (best >= 0) pm.rotY = dmath::atan2(static_cast<float>(dirX[best]),
                                                        static_cast<float>(dirZ[best]));
                }
                w.buildings.push_back(std::move(pm));
            } else {
                // street / crossing / T / end: light sidewalk underlay + road slab with
                // irregular edges, world-space uv (texture tiling) and the chosen surface
                // material; occasional pothole = small dark patch slightly above the slab
                fuhgl::render::MeshData walk =
                    fuhgl::render::shapes::boxData({p.cellSize * 0.5f, 0.02f, p.cellSize * 0.5f},
                                                   {0.55f, 0.55f, 0.52f});
                shiftY(walk, 0.02f);
                appendTransformed(w.pavements, walk, place);
                fuhgl::math::Vec3 surfCol;
                float uvScale = 0.25f;
                roadSurfaceStyle(p.roadSurface, p.wetRoads, surfCol, uvScale);
                appendRoadSlab(w.roads, wx, wz, p.cellSize * 0.44f, 0.045f, surfCol,
                               p.roadIrregularity, rng, uvScale);
                // gate: the street continues half a cell beyond the plate edge (apron), the
                // landscape road starts there
                const int ci = x + gw * z;
                if (std::find(gateCells.begin(), gateCells.end(), ci) != gateCells.end()) {
                    for (int d = 0; d < 4; ++d) {
                        const int nx = x + dirX[d], nz = z + dirZ[d];
                        if (nx >= 0 && nz >= 0 && nx < gw && nz < gw) continue;
                        if (!cellHasRoad(c, w.tiles, d)) continue;
                        const float hc = p.cellSize * 0.44f;
                        const float a0 = 0.5f * p.cellSize * 0.98f, a1 = p.cellSize; // plate edge .. half a cell out
                        float x0 = wx - hc, x1 = wx + hc, z0 = wz - hc, z1 = wz + hc;
                        if (dirX[d] != 0) {
                            x0 = std::min(wx + dirX[d] * a0, wx + dirX[d] * a1);
                            x1 = std::max(wx + dirX[d] * a0, wx + dirX[d] * a1);
                        } else {
                            z0 = std::min(wz + dirZ[d] * a0, wz + dirZ[d] * a1);
                            z1 = std::max(wz + dirZ[d] * a0, wz + dirZ[d] * a1);
                        }
                        appendRoadRect(w.roads, x0, z0, x1, z1, 0.045f, surfCol, uvScale);
                    }
                }
                if (rng.nextf() < p.roadDamage) {
                    const float ph = 0.22f + 0.25f * rng.nextf();
                    appendRoadSlab(w.roads, wx + (rng.nextf() - 0.5f) * p.cellSize * 0.5f,
                                   wz + (rng.nextf() - 0.5f) * p.cellSize * 0.5f, ph, 0.047f,
                                   {0.05f, 0.05f, 0.06f}, 0.f, rng, uvScale);
                }
            }
        }

    if (p.blocksPerDistrict > 0) {
        const float half = size * 0.5f;
        const Voronoi2D v = voronoi2d(p.blocksPerDistrict, {-half, -half}, {half, half}, p.seed ^ 0xB10Cu);
        w.districts = extrudeCells(v, -0.25f, -0.02f, 0.12f, 0.f, 0, {0.36f, 0.34f, 0.30f}, 0.1f);
    }
    // era city wall around the plate with gate openings + gate towers (none in the modern era)
    w.cityWalls = makeCityWall(p.era, size * 0.5f, gw, p.cellSize, gateCells, p.seed ^ 0x3A11u);
}


/// @brief City: WFC layout over a ground plate; street cells get a sidewalk underlay + road
/// slab, block cells a concrete lot + a street-facing procedural house, park cells a lawn +
/// bushes; optional voronoi district plates underneath.
void generateCity(const WorldGenParams& p, GeneratedWorld& w) {
    solveCityLayout(p, w);
    buildCityMeshes(p, w, nullptr, {});
}

} // namespace

float GeneratedWorld::roadDistanceAt(float x, float z) const {
    if (roadDistance.empty() || gridW < 2 || gridH < 2) return 1e9f;
    const float u = std::min(1.f, std::max(0.f, x / sizeX + 0.5f)) * (gridW - 1);
    const float v = std::min(1.f, std::max(0.f, z / sizeZ + 0.5f)) * (gridH - 1);
    const int x0 = static_cast<int>(u), z0 = static_cast<int>(v);
    const int x1 = std::min(gridW - 1, x0 + 1), z1 = std::min(gridH - 1, z0 + 1);
    const float tx = u - x0, tz = v - z0;
    const auto at = [&](int x, int zz) {
        return roadDistance[static_cast<std::size_t>(x) + gridW * zz];
    };
    return (at(x0, z0) * (1.f - tx) + at(x1, z0) * tx) * (1.f - tz) +
           (at(x0, z1) * (1.f - tx) + at(x1, z1) * tx) * tz;
}

float GeneratedWorld::heightAt(float x, float z) const {
    if (gridW < 2 || gridH < 2 || sizeX <= 0.f || sizeZ <= 0.f) return 0.f;
    const float u = std::min(1.f, std::max(0.f, x / sizeX + 0.5f));
    const float v = std::min(1.f, std::max(0.f, z / sizeZ + 0.5f));
    const float fx = u * static_cast<float>(gridW - 1);
    const float fz = v * static_cast<float>(gridH - 1);
    const int x0 = static_cast<int>(fx), z0 = static_cast<int>(fz);
    const int x1 = std::min(gridW - 1, x0 + 1), z1 = std::min(gridH - 1, z0 + 1);
    const float tx = fx - x0, tz = fz - z0;
    const float h00 = heightmap[static_cast<std::size_t>(x0) + gridW * z0];
    const float h10 = heightmap[static_cast<std::size_t>(x1) + gridW * z0];
    const float h01 = heightmap[static_cast<std::size_t>(x0) + gridW * z1];
    const float h11 = heightmap[static_cast<std::size_t>(x1) + gridW * z1];
    const float h = (h00 * (1.f - tx) + h10 * tx) * (1.f - tz) + (h01 * (1.f - tx) + h11 * tx) * tz;
    return h * heightScale;
}

/// @brief Slab color + uv scale per road surface; wet roads are darker (app adds reflection).
void roadSurfaceStyle(RoadSurface s, bool wet, fuhgl::math::Vec3& color, float& uvScale) {
    switch (s) {
        case RoadSurface::Cobble: color = {0.34f, 0.33f, 0.31f}; uvScale = 0.4f; break;  // ~2.5 wu/tile
        case RoadSurface::Paving: color = {0.46f, 0.45f, 0.43f}; uvScale = 0.5f; break;  // 2 wu/tile
        case RoadSurface::Dirt:   color = {0.36f, 0.28f, 0.18f}; uvScale = 0.33f; break;
        case RoadSurface::Asphalt:
        default:                  color = {0.09f, 0.09f, 0.10f}; uvScale = 0.25f; break; // 4 wu/tile
    }
    if (wet) color = color * 0.55f;
}

bool wfcRoadsConnected(const std::vector<WfcCell>& cells, const std::vector<WfcTile>& tiles,
                       int gridW, int gridH) {
    // true when all road cells (tiles with an "r" edge) form one component via shared "r"
    // edges — i.e. no path/park interrupts the street network (0 or 1 components count as connected)
    std::vector<int> compId;
    return labelRoadComponents(cells, tiles, gridW, gridH, compId).size() <= 1;
}

int openCityGate(std::vector<WfcCell>& cells, const std::vector<WfcTile>& tiles, int grid,
                 int side, int along) {
    if (grid < 3 || side < 0 || side > 3 || cells.size() != static_cast<std::size_t>(grid) * grid)
        return -1;
    const int dirX[4] = {1, 0, -1, 0}, dirZ[4] = {0, 1, 0, -1};
    const int inward = kWfcOpposite[side];
    // finds a tile+rotation whose rotated tags are "r" exactly on the directions in `mask`
    // (bit d = direction d) and "s" elsewhere
    auto findTile = [&](unsigned mask, WfcCell& out) {
        for (std::size_t t = 0; t < tiles.size(); ++t)
            for (int rot = 0; rot < 4; ++rot) {
                const auto tags = wfcRotatedTags(tiles[t], rot);
                bool ok = true;
                for (int d = 0; d < 4 && ok; ++d) {
                    const bool r = tags[static_cast<std::size_t>(d)] == "r";
                    const bool s = tags[static_cast<std::size_t>(d)] == "s";
                    ok = ((mask >> d) & 1u) ? r : s;
                }
                if (ok) { out.tile = static_cast<int>(t); out.rot = rot; return true; }
            }
        return false;
    };
    auto roadMask = [&](const WfcCell& c) {
        unsigned m = 0;
        if (c.tile < 0) return m;
        const auto tags = wfcRotatedTags(tiles[static_cast<std::size_t>(c.tile)], c.rot);
        for (int d = 0; d < 4; ++d)
            if (tags[static_cast<std::size_t>(d)] == "r") m |= 1u << d;
        return m;
    };
    // candidate positions along the side, nearest to `along` first (corners excluded)
    std::vector<int> order;
    for (int k = 1; k < grid - 1; ++k) order.push_back(k);
    std::stable_sort(order.begin(), order.end(),
                     [&](int a, int b) { return std::abs(a - along) < std::abs(b - along); });
    for (const int k : order) {
        // border cell of this side at position k
        int x = side == 0 ? grid - 1 : side == 2 ? 0 : k;
        int z = side == 1 ? grid - 1 : side == 3 ? 0 : k;
        const int borderIdx = x + grid * z;
        std::vector<int> march; // non-road cells that become the straight gate street
        int roadIdx = -1;
        for (int step = 0; step < grid; ++step) {
            if (x < 0 || z < 0 || x >= grid || z >= grid) break;
            const int idx = x + grid * z;
            const WfcCell& c = cells[static_cast<std::size_t>(idx)];
            if (c.tile < 0) break;
            if (roadMask(c) != 0) { roadIdx = idx; break; }
            // only lot cells are converted: a plaza ("p" edges) would break its neighbors
            if (tiles[static_cast<std::size_t>(c.tile)].name != "block") break;
            march.push_back(idx);
            x += dirX[inward];
            z += dirZ[inward];
        }
        if (roadIdx < 0) continue;
        // the reached road cell gains an "r" edge towards the gate (= towards `side`)
        WfcCell upgraded;
        if (!findTile(roadMask(cells[static_cast<std::size_t>(roadIdx)]) | (1u << side), upgraded)) continue;
        WfcCell street;
        if (!findTile((1u << side) | (1u << inward), street)) continue;
        // lateral neighbors of the marched cells must be lots/roads with "s" facing the street
        bool lateralOk = true;
        for (const int idx : march) {
            const int cx = idx % grid, cz = idx / grid;
            for (int d = 0; d < 4 && lateralOk; ++d) {
                if (d == side || d == inward) continue;
                const int nx = cx + dirX[d], nz = cz + dirZ[d];
                if (nx < 0 || nz < 0 || nx >= grid || nz >= grid) continue;
                const WfcCell& nc = cells[static_cast<std::size_t>(nx) + grid * nz];
                if (nc.tile < 0) continue;
                const auto tags = wfcRotatedTags(tiles[static_cast<std::size_t>(nc.tile)], nc.rot);
                if (tags[static_cast<std::size_t>(kWfcOpposite[d])] != "s") lateralOk = false;
            }
        }
        if (!lateralOk) continue;
        cells[static_cast<std::size_t>(roadIdx)] = upgraded;
        for (const int idx : march) cells[static_cast<std::size_t>(idx)] = street;
        return borderIdx;
    }
    return -1;
}

std::vector<WfcTile> makeCityTiles() {
    // edge tags in cyclic dir order (E, S, W, N); rotations are handled by the WFC solver
    return {
        {"block", 4.f, {"s", "s", "s", "s"}},   // building lot (fills the border ring too)
        {"plaza", 1.2f, {"p", "p", "p", "p"}},   // park square, only next to plazas
        {"streetH", 1.f, {"r", "s", "r", "s"}}, // road along E-W
        {"streetV", 1.f, {"s", "r", "s", "r"}}, // road along N-S (rotation of streetH)
        {"cross", 0.4f, {"r", "r", "r", "r"}},   // 4-way crossing
        {"tE", 0.6f, {"r", "r", "r", "s"}},      // T junction: road to E, S, W
        {"endE", 0.35f, {"r", "s", "s", "s"}},   // dead end to E
        {"cornerES", 0.45f, {"r", "r", "s", "s"}}, // L-bend E<->S (streets can turn corners)
    };
}

WorldGenParams worldPresetParams(unsigned seed) {
    WorldGenParams p;
    p.mode = WorldGenParams::Mode::World;
    p.seed = seed;
    p.worldSize = 380.f;
    p.terrainGrid = 193;       // ~2 m cells
    p.terrainHeight = 30.f;
    p.warpStrength = 0.6f;
    p.heightExponent = 0.85f;
    p.waterLevel = 0.30f;      // lake + river channels
    p.lakeRadius = 58.f;
    p.contOcean = 0.28f;       // mostly land: a lake, rivers and a bit of coast, not an archipelago
    p.contCoast = 0.34f;
    p.contPlains = 0.68f;
    p.riverCount = 10;
    p.treeCount = 520;
    p.bushCount = 600;
    p.rockCount = 90;
    p.grassBlades = 16000;
    p.treeMinDist = 4.5f;
    p.cityCount = 1;
    p.cityGrid = 8;            // 64 m city plate
    p.cellSize = 8.f;
    p.buildingHeight = 7.f;
    p.blocksPerDistrict = 16;
    p.parkFraction = 0.15f;
    p.villageCount = 3;
    p.housesPerVillage = 14;
    p.settlementCount = 4;     // hamlets
    p.housesPerSettlement = 5;
    p.settlementMinDist = 40.f;
    p.clutterCount = 1500;
    return p;
}

GeneratedWorld generateWorld(const WorldGenParams& params) { return generateWorld(params, nullptr); }

GeneratedWorld generateWorld(const WorldGenParams& paramsIn, WorldGenReport* report) {
    // era rule layer on the parameters (no-op for Era::Modern -> worlds unchanged)
    WorldGenParams params = paramsIn;
    params.roads.era = params.era;
    if (params.era != Era::Modern && params.roadSurface == RoadSurface::Asphalt)
        params.roadSurface = params.era == Era::Medieval ? RoadSurface::Cobble : RoadSurface::Paving;
    GeneratedWorld w;
    w.mode = params.mode;
    w.seed = params.seed;
    if (report) *report = WorldGenReport{};
    // geo import: fit the measured heightmap to the grid; its height range and water level
    // become the terrain height / water level every later stage reads
    ImportedTerrainFit fit;
    const bool useImport = params.mode != WorldGenParams::Mode::City && params.importedTerrain &&
                           params.importedTerrain->valid();
    if (useImport) {
        fit = fitImportedTerrain(*params.importedTerrain, params.terrainGrid, params.worldSize,
                                 params.importedVerticalExaggeration, params.importedWaterMeters,
                                 params.terrainHeight);
        params.terrainGrid = fit.grid;
        params.terrainHeight = fit.heightScale;
        params.waterLevel = fit.waterLevel;
        params.lakeRadius = 0.f;
    }
    StageRunner stages{params, w, report};
    if (params.mode == WorldGenParams::Mode::City) {
        generateCity(params, w);
        stages.stage(WorldStage::City);
    } else {
        generateLandscape(params, w, stages, useImport ? &fit : nullptr);
    }
    return w;
}

const char* worldStageName(WorldStage s) {
    switch (s) {
    case WorldStage::Terrain: return "terrain";
    case WorldStage::Hydrology: return "hydrology";
    case WorldStage::Climate: return "climate";
    case WorldStage::Settlements: return "settlements";
    case WorldStage::Vegetation: return "vegetation";
    case WorldStage::Life: return "life";
    case WorldStage::City: return "city";
    case WorldStage::Done: return "done";
    }
    return "?";
}

WorldStage WorldGenReport::firstDivergence(const WorldGenReport& other) const {
    const std::size_t n = std::min(stages.size(), other.stages.size());
    for (std::size_t i = 0; i < n; ++i)
        if (stages[i].stage != other.stages[i].stage || stages[i].hash != other.stages[i].hash) return stages[i].stage;
    if (stages.size() != other.stages.size()) return n < stages.size() ? stages[n].stage : other.stages[n].stage;
    return WorldStage::Done;
}

} // namespace fuhglgraphics::procedural

// ---------------------------------------------------------------------------------------
// Phase 17: world determinism fingerprint
// ---------------------------------------------------------------------------------------
namespace fuhglgraphics::procedural {

namespace {
struct DualHash {
    std::uint64_t exact = 1469598103934665603ull, quant = 1469598103934665603ull;
    float quantum = 1e-3f;
    static void mix(std::uint64_t& h, const void* p, std::size_t n) {
        const auto* c = static_cast<const unsigned char*>(p);
        for (std::size_t i = 0; i < n; ++i) {
            h ^= c[i];
            h *= 1099511628211ull;
        }
    }
    void f(float v) {
        mix(exact, &v, sizeof v);
        const long long q = std::isfinite(v) ? std::llround(static_cast<double>(v) / quantum) : 0x7fffffffll;
        mix(quant, &q, sizeof q);
    }
    void i(long long v) {
        mix(exact, &v, sizeof v);
        mix(quant, &v, sizeof v);
    }
    void floats(const std::vector<float>& v) {
        i(static_cast<long long>(v.size()));
        for (float x : v) f(x);
    }
    void bytes(const std::vector<unsigned char>& v) {
        i(static_cast<long long>(v.size()));
        mix(exact, v.data(), v.size());
        mix(quant, v.data(), v.size());
    }
    void mesh(const fuhgl::render::MeshData& m) {
        floats(m.vertices);
        i(static_cast<long long>(m.indices.size()));
        for (unsigned x : m.indices) i(x);
    }
    void placed(const std::vector<PlacedMesh>& list, bool meshes) {
        i(static_cast<long long>(list.size()));
        for (const PlacedMesh& pm : list) {
            f(pm.position.x); f(pm.position.y); f(pm.position.z);
            f(pm.rotY); f(pm.scale);
            i(pm.prototype);
            if (pm.housePrototype >= 0) { i(pm.housePrototype); f(pm.tint.x); } // C5 (absent when unpooled: old hashes unchanged)
            if (meshes) mesh(pm.mesh);
        }
    }
};
} // namespace

std::string WorldHash::hex() const {
    char b[17];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(quantized));
    return b;
}

WorldHash worldHash(const GeneratedWorld& w, float quantum) {
    WorldHash out;
    DualHash all;
    all.quantum = quantum;
    auto stage = [&](const char* name, auto&& fn) {
        DualHash h;
        h.quantum = quantum;
        fn(h);
        out.parts.emplace_back(name, h.quant);
        DualHash::mix(all.exact, &h.exact, sizeof h.exact); // exact parts only into the exact total
        DualHash::mix(all.quant, &h.quant, sizeof h.quant);
    };
    stage("terrain", [&](DualHash& h) {
        h.i(w.gridW); h.i(w.gridH); h.f(w.sizeX); h.f(w.sizeZ); h.f(w.heightScale); h.f(w.waterLevelWorld);
        h.floats(w.heightmap);
    });
    stage("climate", [&](DualHash& h) { h.floats(w.temperature); h.floats(w.humidity); h.bytes(w.biome); });
    stage("hydrology", [&](DualHash& h) { h.floats(w.flowmap); h.bytes(w.pondMask); });
    stage("surface", [&](DualHash& h) { h.bytes(w.splatmap); });
    stage("roads", [&](DualHash& h) { h.floats(w.roadMask); h.floats(w.rutMask); h.placed(w.roadProps, true); });
    stage("settlements", [&](DualHash& h) {
        h.i(static_cast<long long>(w.settlements.size()));
        for (const Settlement& st : w.settlements) {
            h.f(st.center.x); h.f(st.center.y); h.f(st.radius); h.f(st.importance);
            h.i(static_cast<long long>(st.houseCount)); h.i(static_cast<int>(st.kind));
        }
        h.i(static_cast<long long>(w.cities.size()));
        for (const PlacedCity& c : w.cities) { h.f(c.origin.x); h.f(c.origin.z); h.i(c.grid); }
    });
    stage("buildings", [&](DualHash& h) {
        h.placed(w.buildings, true);
        if (!w.housePrototypes.empty()) { // C5 pooled houses (absent otherwise: old hashes unchanged)
            h.i(static_cast<long long>(w.housePrototypes.size()));
            for (const PlacedMesh& proto : w.housePrototypes) {
                h.mesh(proto.mesh);
                h.mesh(proto.roofMesh);
                h.mesh(proto.detailMesh);
                h.mesh(proto.glassMesh);
                h.mesh(proto.interiorMesh);
                h.mesh(proto.doorMesh);
            }
        }
    });
    stage("city", [&](DualHash& h) {
        h.i(w.cityW); h.i(w.cityH);
        h.i(static_cast<long long>(w.cells.size()));
        // era landmarks + walls (empty in the modern era -> modern hashes unchanged)
        if (!w.landmarks.empty()) h.placed(w.landmarks, false);
        if (w.cityWalls.vertexCount() > 0) h.i(static_cast<long long>(w.cityWalls.vertexCount()));
        for (const auto& c : w.cities) {
            if (!c.landmarks.empty()) h.placed(c.landmarks, false);
            if (c.walls.vertexCount() > 0) h.i(static_cast<long long>(c.walls.vertexCount()));
        }
    });
    stage("vegetation", [&](DualHash& h) {
        h.placed(w.trees, true);
        h.placed(w.bushes, true);
        h.i(static_cast<long long>(w.vegetationPrototypes.size()));
        for (const auto& m : w.vegetationPrototypes) h.mesh(m);
    });
    stage("rocks", [&](DualHash& h) { h.placed(w.rocks, false); });
    stage("clutter", [&](DualHash& h) {
        h.i(static_cast<long long>(w.clutter.size()));
        for (const ClutterItem& c : w.clutter) {
            h.i(static_cast<int>(c.kind)); h.f(c.position.x); h.f(c.position.y); h.f(c.position.z);
            h.f(c.rotY); h.f(c.scale);
        }
    });
    out.exact = all.exact;
    out.quantized = all.quant;
    return out;
}

} // namespace fuhglgraphics::procedural
