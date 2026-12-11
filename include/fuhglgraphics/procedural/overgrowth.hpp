#pragma once

/// @file overgrowth.hpp
/// @brief PA-3b: plants that grow on existing geometry. Ivy strands climb walls
/// from their foot, follow the surface around corners and over edges, branch,
/// and carry lobed leaves; roots crawl down from top edges (or from given
/// points such as tree bases) and spread over the floor; vines hang from
/// overhangs. Growth walks over the host triangles (closest-point snapping on a
/// uniform grid), so any mesh works: dungeon walls, ruins, houses, cave rock,
/// props.
///
/// Conventions: meters, Y up, host meshes in world space. Output meshes are
/// world-space, indexed and vertex-colored (leaves are double-sided: both faces
/// are emitted). CPU-only and deterministic.

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

inline constexpr unsigned kOvergrowthGeneratorVersion = 1;

struct OvergrowthParams {
    unsigned seed = 1;
    int ivyStrands = 24;              ///< 0..400 climbing strands (seeded at the foot of steep faces)
    float ivyLength = 4.f;            ///< .3..30 m, max length of a main strand
    float ivyBranching = .35f;        ///< 0..1, side shoots per meter
    float leafDensity = .8f;          ///< 0..1
    float leafSize = .11f;            ///< .03...4 m
    int rootStrands = 6;              ///< 0..200 roots (seeded on top edges)
    float rootLength = 3.5f;          ///< .3..30 m
    float rootThickness = .06f;       ///< .01...4 m at the start
    int hangingVines = 8;             ///< 0..400 vines hanging from overhangs / top edges
    float vineLength = 1.6f;          ///< .2..10 m
    float season = 0;                 ///< 0 = summer green .. 1 = autumn red
    float stepLength = .06f;          ///< .02...3 m growth step (detail vs. speed)
    /// Optional explicit start points (world space). They are snapped to the
    /// nearest host surface; when given, the matching auto-seeding is skipped.
    std::vector<fuhgl::math::Vec3> ivySeeds, rootSeeds, vineSeeds;
    /// Optional region: auto-seeds only inside [regionMin, regionMax] (ignored when min > max).
    fuhgl::math::Vec3 regionMin{1, 1, 1}, regionMax{-1, -1, -1};
};

struct OvergrowthStrand {
    enum class Kind { Ivy, Root, Vine } kind = Kind::Ivy;
    std::vector<fuhgl::math::Vec3> path;   ///< stem center line
    int parent = -1;                        ///< branching parent strand
};

struct OvergrowthMesh {
    fuhgl::render::MeshData stems;          ///< ivy and vine stems (woody, thin)
    fuhgl::render::MeshData leaves;         ///< lobed leaves, double-sided
    fuhgl::render::MeshData roots;          ///< roots (bark, thick)
    std::vector<OvergrowthStrand> strands;
    std::size_t leafCount = 0;
    std::uint64_t contentHash = 0;
};

/// Grows plants over the host meshes (world space). Fails for invalid
/// parameters or when the hosts have no triangles.
bool growOvergrowth(const std::vector<const fuhgl::render::MeshData*>& hosts, const OvergrowthParams& params,
                    OvergrowthMesh& out, std::string* error = nullptr);

}  // namespace fuhglgraphics::procedural
