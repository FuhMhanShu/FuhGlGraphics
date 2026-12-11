#pragma once

/// @file character_bake.hpp
/// @brief Character pipeline, step 1 bake: turns the procedural generators (G32 humans,
/// zombies, creatures) into a `CharacterAsset` with ONE topology per LOD and morph targets
/// on it — no generative AI, only skeleton transforms, SDF projection and linear algebra.
///
/// Morph targets with a shared topology: the base mesh is meshed once per LOD (marching
/// cubes of the layered anatomy SDF). A target shape (other blueprint: taller, heavier,
/// older, ...) is a different SDF on a different skeleton; every base vertex is carried
/// over by its skin weights: per joint an affine bone map (bone axis rotation + axial
/// stretch + radial scale, or per-axis ellipsoid scale for joints without a bone), blended
/// with the vertex' 4 skin weights, then Newton-projected onto the target's zero level set
/// (p -= f(p) grad f / |grad f|^2, step-limited). delta = p_target - p_base.
/// Facial expressions (jaw open, smile, frown, brow raise, blinks) are analytic
/// displacement fields in head space around skeleton landmarks (lips, brows, lids).
///
/// Zombies: the rest pose keeps the arms hanging (clean skin weights); the outstretched
/// zombie arms, head loll and lunges live in the clips ("idle", "walk", "attack"), and
/// "Decay" is a continuous morph target (emaciation, deeper wounds) on the zombie topology.
/// Every asset (humans, zombies, creatures) gets a skeleton with bind data and clips
/// ("idle", "walk", "run" or the zombie set).

#include <fuhglgraphics/character/character_asset.hpp>
#include <fuhglgraphics/character/character_morph.hpp>
#include <fuhglgraphics/procedural/creature_rig.hpp>
#include <fuhglgraphics/procedural/creaturegen.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>

#include <vector>

namespace fuhglgraphics::character {

/// @brief Bake settings. Defaults target LOD0 ~40k vertices for an adult human.
struct CharacterBakeOptions {
    std::vector<int> lodResolutions{320, 220, 150, 100, 64}; ///< marching-cubes grid per LOD
    std::vector<float> lodDistances{4.f, 10.f, 25.f, 60.f, 1e9f}; ///< max camera distance per LOD
    unsigned threads = 0;            ///< 0 = hardware concurrency
    float denseCoverage = 0.35f;     ///< targets touching more vertices are stored dense
    float deltaEpsilon = 2e-5f;      ///< |delta| below this (world units) is dropped
    int projectionIterations = 6;    ///< Newton steps onto the target surface
    bool bodyTargets = true;         ///< stature/weight/muscle/age/sex (creatures: mass/fat/legs/...)
    bool faceTargets = true;         ///< jaw / brow ridge (humans)
    bool expressions = true;         ///< jaw open, smile L/R, frown, brow raise, blink L/R (humans)
    bool nude = false;               ///< humans: no clothing/shoes, skin everywhere (reference sheets)
    int clipFrames = 24;             ///< keys per gait cycle
    int regressorClusterSize = 48;   ///< initial vertices per joint in the joint regressor
    bool correctives = true;         ///< bake pose-space correctives + drivers (LODs with LodPsd)
    /// @brief Strand budget per LOD for human hair (0 = scalp layer only); empty = no strands
    std::vector<int> hairStrands{4200, 2000, 800, 0, 0};
    /// @brief Human heads: marching-cubes resolution of a separate head region per LOD (across
    /// its longest side, ~1.2 head heights: 220 ~ 1.2 mm voxels), stitched into the body mesh
    /// along a plane through the neck; 0 = the head keeps the body resolution
    std::vector<int> headResolutions{220, 120, 0, 0, 0};
    std::uint32_t textureSize = 512; ///< detail / wrinkle / iris map resolution (tiling maps)
    /// @brief Humans: fantasy mode (robot, warrior, vampire, demon) applied to every shape,
    /// the look and the gait (exclusive with the zombie mode)
    procedural::HumanModeParams mode{};
};

/// @brief Bakes a human (or, with `zombie`, a human zombie) character asset.
CharacterAsset bakeHumanCharacter(const procedural::HumanTraits& traits, unsigned seed,
                                  const CharacterBakeOptions& options = {},
                                  const procedural::ZombieParams* zombie = nullptr);

/// @brief Bakes a G32 creature (or zombie creature) character asset.
CharacterAsset bakeCreatureCharacter(const procedural::Ecology& ecology, unsigned seed,
                                     const CharacterBakeOptions& options = {},
                                     const procedural::ZombieParams* zombie = nullptr);

// --- building blocks (custom generators reuse these) ------------------------------------

/// @brief Skeleton graph -> joint hierarchy with bind data (names, parents, primary bone
/// children, L/R mirror partners, sides, bind positions, inverse binds).
SkeletonData skeletonFromProcedural(const procedural::Skeleton& skel);

/// @brief Per-vertex tangents from the uv parameterization (u wraps: seam triangles are
/// unwrapped), Gram-Schmidt against the normal, handedness in w.
void computeTangents(MeshStreams& mesh);

/// @brief Area-weighted vertex normals of arbitrary positions on the mesh topology.
void computeVertexNormals(const MeshStreams& topology, const float* px, const float* py, const float* pz,
                          FloatStream& nx, FloatStream& ny, FloatStream& nz);

/// @brief Builds the sparse linear joint regressor on `mesh` (K nearest vertices per joint,
/// expands poorly conditioned neighbourhoods; Gaussian x skin-weight prior,
/// weighted minimum-norm correction: sum a = 1 and
/// sum a V = J_bind exactly).
JointRegressor buildJointRegressor(const MeshStreams& mesh, const SkeletonData& skel, int clusterSize);

/// @brief Carries the base vertices onto a target shape (skeleton + anatomy) by skin-weight
/// blended bone maps + Newton projection onto the target SDF. Writes positions and SDF
/// gradient normals into `out`. Joints are matched by name (missing ones fall back to the
/// nearest matched ancestor).
void transferToShape(const MeshStreams& base, const procedural::Skeleton& baseSkel,
                     const procedural::Skeleton& targetSkel, const procedural::Anatomy& targetAnatomy,
                     int iterations, unsigned threads, MorphedMesh& out);

/// @brief Replaces the part of `body` above the plane y = `cutY` by `head` (a finer mesh of
/// the same surface covering that part): both are clipped exactly at the plane, the two
/// boundary loops on the plane are zippered into one closed, consistently oriented mesh.
/// Returns false (and leaves `body` unchanged) unless each side has exactly one boundary
/// loop on the plane and no other boundary. Vertex attributes (11 floats, curvature,
/// material) are interpolated at the cut.
bool stitchRegionMesh(procedural::SurfaceMasks& body, const procedural::SurfaceMasks& head, float cutY);

/// @brief Human heads at a finer resolution: meshes the head region (all head prims, down
/// to a cut plane 0.2 head heights below the chin center) at `resolution` and stitches it
/// into `surf`. Returns false when the skeleton has no head/chin or the stitch failed.
bool refineHeadRegion(procedural::SurfaceMasks& surf, const procedural::Skeleton& skel,
                      const procedural::Anatomy& anatomy, int resolution);

/// @brief Interleaved MeshData (pos/normal/color/uv) of a LOD, optionally with morphed
/// positions/normals (existing renderer, GPU skinner, glTF export).
fuhgl::render::MeshData toMeshData(const MeshStreams& mesh, const MorphedMesh* morphed = nullptr);

/// @brief Skin weights in the G6 layout (uint8 joints, float weights).
anim::SkinWeights toSkinWeights(const MeshStreams& mesh);

/// @brief G32 rig view of a (retargeted) skeleton, e.g. for `procedural::exportRiggedGlb`.
procedural::CreatureRig toCreatureRig(const SkeletonData& skel);

} // namespace fuhglgraphics::character
