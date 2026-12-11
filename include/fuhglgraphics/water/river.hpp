#pragma once

/// @file river.hpp
/// @brief Water 2.0: procedural rivers and waterfalls on any height field.
///
/// `traceRiver()` lets water find its own way down a terrain: from a spring it follows the
/// steepest descent (with a little meander noise and momentum), pushes through small pits
/// (the water rises until it spills over), and stops in a lake (`sinkLevel`) or at the map
/// border. Along the course it derives the hydraulics that drive the look:
///
/// - **water surface** — monotone downhill (water never flows uphill), sitting `bankDrop`
///   below the banks;
/// - **discharge** Q grows with the catchment (tributaries) — the river widens downstream;
/// - **speed** from the slope (Manning-like, v ~ sqrt(slope)), and by continuity
///   Q = width * depth * speed the river narrows and turns into **rapids** where it is fast;
/// - **waterfalls** — where the surface drops more than `fallMinHeight` over a short run, the
///   ribbon is cut at the lip and a free-falling **curtain** (ballistic sheet, v0 from the
///   river speed) drops into a carved **plunge pool** with foam and spray;
/// - **foam** — rapids, the plunge pool (decaying downstream) and the waterfall curtain.
///
/// The result carries render-ready meshes (11 floats/vertex, `MeshData` layout) for the
/// flowing-water pass (`water::FlowWaterItem`, `scene::FlowWaterComponent`):
/// `color` = world flow velocity in m/s, `uv.x` = foam 0..1, `uv.y` = water depth in m.
/// `RiverCarver` cuts the bed, the banks and the plunge pools into the app's height field
/// (`carve(x, z, h)`), so terrain and water fit together.
///
/// Pure CPU, deterministic per seed, no GL. Namespace fuhglgraphics::water.

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <functional>
#include <vector>

namespace fuhglgraphics::water {

/// @brief Terrain height at world (x, z).
using HeightFn = std::function<float(float, float)>;

/// @brief Input of traceRiver().
struct RiverParams {
    fuhgl::math::Vec2 source{0.f, 0.f}; ///< spring position (world xz)
    fuhgl::math::Vec2 initialDir{0.f, 0.f}; ///< optional first direction (0 = steepest descent)
    float sourceDischarge = 2.f;   ///< m^3/s at the spring
    float dischargeGrowth = 0.04f; ///< m^3/s added per meter of course (tributaries, ground water)
    float step = 1.5f;             ///< course sample spacing in m
    int maxSteps = 1200;           ///< hard cap on samples
    float meander = 0.35f;         ///< 0..1 lateral noise on the course (0 = straight descent)
    float meanderScale = 0.035f;   ///< meander noise frequency (1/m)
    float inertia = 0.75f;         ///< 0..1 how much the course keeps its direction
    float bankDrop = 0.45f;        ///< water surface below the bank terrain (m)
    float minSurfaceSlope = 0.002f;///< minimum surface fall per meter (water keeps moving)
    float roughness = 0.035f;      ///< Manning n (0.03 = clean channel, 0.05 = boulders)
    float minSpeed = 0.35f;        ///< m/s floor (lowland)
    float maxSpeed = 6.f;          ///< m/s cap (rapids)
    float depthPerDischarge = 0.28f; ///< depth = depthPerDischarge * Q^0.4 (hydraulic geometry)
    float rapidsSlope = 0.08f;     ///< surface slope where white water starts
    float fallMinHeight = 2.f;     ///< a drop of at least this height over one run is a waterfall
    float fallMaxRun = 4.5f;       ///< ... measured over at most this horizontal run (m)
    float sinkLevel = -1e9f;       ///< the river ends when its surface reaches this level (lake)
    float plungeDepth = 1.6f;      ///< extra pool depth below a waterfall (m)
    fuhgl::math::Vec2 boundsMin{-1e9f, -1e9f}; ///< the course stops at these world bounds
    fuhgl::math::Vec2 boundsMax{1e9f, 1e9f};
    int crossSegments = 8;         ///< ribbon vertices across = crossSegments + 1
    float bankOverlap = 0.35f;     ///< ribbon extends this fraction of the half width into the banks
    unsigned seed = 1;
};

/// @brief One sample of the river course.
struct RiverPoint {
    fuhgl::math::Vec3 pos;       ///< centerline at the water surface (world)
    fuhgl::math::Vec2 dir{0.f, 1.f}; ///< horizontal flow direction (normalized)
    float distance = 0.f;        ///< course length from the spring (m)
    float terrain = 0.f;         ///< original terrain height at the centerline
    float discharge = 0.f;       ///< Q in m^3/s
    float width = 0.f;           ///< surface width (m)
    float depth = 0.f;           ///< water depth at the centerline (m)
    float speed = 0.f;           ///< mean flow speed (m/s)
    float slope = 0.f;           ///< surface slope (fall per meter) toward the next sample
    float foam = 0.f;            ///< white water 0..1 (rapids, plunge pool)
    bool lip = false;            ///< a waterfall starts after this sample
};

/// @brief One waterfall of a river.
struct Waterfall {
    fuhgl::math::Vec3 lip;       ///< top center (water surface at the edge)
    fuhgl::math::Vec3 base;      ///< bottom center (pool surface where the curtain lands)
    fuhgl::math::Vec2 dir{0.f, 1.f}; ///< horizontal flow direction over the edge
    float width = 0.f;           ///< curtain width at the lip (m)
    float height = 0.f;          ///< free-fall height (m)
    float speed = 0.f;           ///< horizontal launch speed at the lip (m/s)
    float impactSpeed = 0.f;     ///< speed at the pool (m/s): sqrt(v0^2 + 2 g h)
    float throwDistance = 0.f;   ///< horizontal distance of the ballistic sheet (m)
    int pathIndex = 0;           ///< index of the lip sample in River::path
};

/// @brief A traced river: course, waterfalls and render meshes.
struct River {
    std::vector<RiverPoint> path;
    std::vector<Waterfall> falls;
    fuhgl::render::MeshData surface;  ///< flowing ribbon (all reaches, cut at the waterfalls)
    fuhgl::render::MeshData curtains; ///< waterfall sheets (free fall, ballistic arc)
    std::vector<fuhgl::math::Vec3> sprayPoints; ///< plunge-pool spray/mist emitter positions
    float length = 0.f;               ///< course length (m)
    float drop = 0.f;                 ///< total surface fall spring -> mouth (m)
    bool reachedSink = false;         ///< ended in the lake (sinkLevel)
    fuhgl::math::Vec3 mouth;          ///< last surface point
};

/// @brief Traces a river down `height` from `p.source` and builds its meshes (see file doc).
/// Deterministic per params.
River traceRiver(const HeightFn& height, const RiverParams& p);

/// @brief Builds the ribbon + curtain meshes of an already traced (or hand-edited) course:
/// call it after changing `river.path` / `river.falls`. traceRiver() calls it itself.
void buildRiverMeshes(River& river, const RiverParams& p);

/// @brief Flow speed (m/s) of a wide channel from Manning's equation
/// v = (1/n) R^(2/3) S^(1/2) with hydraulic radius R ~ depth, clamped to [minV, maxV].
float manningSpeed(float depth, float slope, float roughness, float minV, float maxV);

/// @brief Ballistic waterfall sheet: horizontal throw (m) of water leaving the lip with
/// horizontal speed `v0` (m/s) and falling `height` (m): x = v0 * sqrt(2 h / g).
float waterfallThrow(float v0, float height);

/// @brief Cuts rivers into a height field: riverbed (parabolic cross section), sloped banks,
/// plunge pools below waterfalls and low levees where the terrain beside the river is lower
/// than the water. Build once per set of rivers, then filter every terrain sample through
/// `carve()`. Nearest-segment queries use a uniform grid (fast for whole height maps).
class RiverCarver {
public:
    explicit RiverCarver(const std::vector<const River*>& rivers, float cellSize = 8.f);
    explicit RiverCarver(const River& river, float cellSize = 8.f);

    /// @brief Carved terrain height at (x, z) given the original height `h`.
    float carve(float x, float z, float h) const;
    /// @brief Water surface height at (x, z) when the point lies inside a river channel
    /// (returns false outside). `foam` / `speed` receive the local values when non-null.
    bool waterAt(float x, float z, float* surface, float* foam = nullptr, float* speed = nullptr) const;

private:
    struct Seg {
        fuhgl::math::Vec2 a, b;
        float wa, wb;          // surface heights
        float ha, hb;          // half widths
        float da, db;          // depths
        float fa, fb;          // foam
        float va, vb;          // speeds
        float pool;            // plunge-pool extra depth at b (0 = none)
    };
    void build(const std::vector<const River*>& rivers);
    bool nearest(float x, float z, const Seg*& seg, float& t, float& dist) const;
    std::vector<Seg> segs_;
    std::vector<std::vector<int>> grid_;
    fuhgl::math::Vec2 gmin_{0.f, 0.f};
    int gw_ = 0, gh_ = 0;
    float cell_ = 8.f;
    float maxReach_ = 0.f;
};

} // namespace fuhglgraphics::water
