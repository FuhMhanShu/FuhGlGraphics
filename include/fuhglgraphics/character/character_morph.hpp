#pragma once

/// @file character_morph.hpp
/// @brief Character pipeline, step 1 runtime: blendshape morphing (CPU SIMD + GLSL compute)
/// and joint retargeting of the skeleton after morphing.
///
/// Morphing: V = V_base + sum_i w_i * D_i, N = normalize(N_base + sum_i w_i * dN_i),
/// T = Gram-Schmidt(T_base, N). Only targets with |w| > epsilon are walked ("active list").
/// Dense targets run as SIMD axpy over the SoA streams (SSE / AVX+FMA / NEON when the
/// compiler targets them, scalar otherwise), sparse ones as indexed scatter. The work splits
/// into independent vertex ranges (`applyMorphsRange`) for a job system.
///
/// GPU: `packMorphsForGpu()` transposes the target-major deltas into a vertex-major CSR
/// (one thread per vertex, no atomics, half-float deltas: 16 bytes per entry) for the
/// compute shader `morphComputeShaderGlsl()`; `emulateGpuMorph()` is its bit-faithful CPU
/// reference (unit tests, no GL needed).
///
/// Retargeting: the joint regressor is linear, so J(w) = J_base + sum_i w_i * dJ_i — then the
/// inverse bind matrices / dual quaternions are rebuilt from the new joints and clips are
/// replayed with the new bone offsets (rotations kept, translations rescaled).

#include <fuhglgraphics/character/character_asset.hpp>

#include <cstdint>
#include <vector>

namespace fuhglgraphics::character {

// --- CPU morphing -----------------------------------------------------------------------

/// @brief Output streams of a morph evaluation (same vertex order as the LOD).
struct MorphedMesh {
    std::uint32_t vertexCount = 0;
    FloatStream px, py, pz;
    FloatStream nx, ny, nz;
    std::vector<fuhgl::math::Vec4> tangent;
    void resize(std::uint32_t n);
};

/// @brief One target with a non-negligible weight.
struct ActiveMorph {
    std::uint32_t target = 0;
    float weight = 0.f;
};

/// @brief Compacts `weights` (one per morph target) into the active list, clamping each
/// weight into the target's [minWeight, maxWeight]; |w| <= epsilon is skipped.
std::vector<ActiveMorph> gatherActiveMorphs(const std::vector<MorphTargetInfo>& targets,
                                            const std::vector<float>& weights, float epsilon = 1e-4f);

/// @brief Evaluates vertices [begin, end) of `lod` into `out` (already sized via resize()).
/// Ranges are independent: call from several threads with disjoint ranges.
void applyMorphsRange(const CharacterLod& lod, const std::vector<ActiveMorph>& active,
                      std::uint32_t begin, std::uint32_t end, MorphedMesh& out);

/// @brief Evaluates the whole LOD (single thread).
void applyMorphs(const CharacterLod& lod, const std::vector<ActiveMorph>& active, MorphedMesh& out);

/// @brief Plain scalar reference implementation (tests / validation of the SIMD path).
void applyMorphsReference(const CharacterLod& lod, const std::vector<ActiveMorph>& active,
                          MorphedMesh& out);

/// @brief Name of the SIMD path compiled in ("avx2+fma", "sse2", "neon" or "scalar").
const char* morphSimdPath();

// --- GPU morphing (vertex-major CSR) ----------------------------------------------------

/// @brief std430-compatible buffers of the morph compute pass.
/// Bindings (see `morphComputeShaderGlsl()`):
///   0 BaseVertex  { vec4 pos; vec4 nrm; vec4 tan; }[vertexCount]   (w: 1, 0, handedness)
///   1 VertexRange { uint offset; uint count; }[vertexCount]
///   2 MorphEntry  { uvec4 e; }[entryCount]  e.x = half2(dp.x, dp.y), e.y = half2(dp.z, dn.x),
///                                            e.z = half2(dn.y, dn.z), e.w = target index
///   3 Weights     { float w; }[targetCount]
///   4 OutVertex   { vec4 pos; vec4 nrm; vec4 tan; }[vertexCount]
struct GpuMorphBuffers {
    std::uint32_t vertexCount = 0;
    std::uint32_t targetCount = 0;
    std::vector<float> baseVertex;          ///< 12 floats per vertex
    std::vector<std::uint32_t> vertexRange; ///< 2 per vertex
    std::vector<std::uint32_t> entries;     ///< 4 per entry
    std::size_t entryCount() const { return entries.size() / 4; }
    std::size_t byteSize() const;
};

/// @brief Packs one LOD for the GPU morph pass (deltas quantized to half floats).
GpuMorphBuffers packMorphsForGpu(const CharacterLod& lod, std::uint32_t targetCount);

/// @brief CPU emulation of the compute shader on the packed buffers (`weights` per target,
/// already clamped). Used to validate the packing against `applyMorphs()`.
void emulateGpuMorph(const GpuMorphBuffers& buf, const std::vector<float>& weights, MorphedMesh& out);

/// @brief GLSL 4.30 compute shader of the morph pass (local_size_x = 64; dispatch
/// ceil(vertexCount / 64) groups; uniform uint uVertexCount at location 0).
const char* morphComputeShaderGlsl();

/// @brief IEEE half conversions (round to nearest even), as used by the GPU packing.
std::uint16_t floatToHalf(float f);
float halfToFloat(std::uint16_t h);

// --- joint retargeting ------------------------------------------------------------------

/// @brief Applies the regressor to arbitrary deformed positions (SoA): J_j = sum a_k V_k.
void regressJoints(const JointRegressor& reg, const float* px, const float* py, const float* pz,
                   std::vector<fuhgl::math::Vec3>& joints);

/// @brief Retargets the skeleton to the morph weights via the linear shortcut
/// J(w) = J_base + sum_i w_i dJ_i, then rebuilds local offsets, inverse bind matrices and
/// inverse bind dual quaternions (skinning matrices after morphing).
void retargetSkeleton(const CharacterAsset& asset, const std::vector<ActiveMorph>& active,
                      SkeletonData& out);

/// @brief Same from explicit joint positions (e.g. `regressJoints()` of a sculpted mesh).
void retargetSkeleton(const SkeletonData& base, const std::vector<fuhgl::math::Vec3>& joints,
                      SkeletonData& out);

/// @brief Model-space joint transforms of one animation frame.
struct JointPose {
    std::vector<fuhgl::math::Vec3> pos;
    std::vector<fuhgl::math::Quat> rot;
};

/// @brief Samples a clip authored on `authored` (the asset's base skeleton) for the
/// retargeted skeleton `target`: joint rotations are kept, the clip's local translations
/// keep their offset from the authored bind offsets rescaled by the hip-height ratio, and
/// the bind offsets are replaced by the retargeted ones (bone lengths follow the morph).
void sampleRetargetedClip(const SkeletonData& authored, const SkeletonData& target,
                          const CharacterClip& clip, float time, JointPose& out);

/// @brief Skinning palette of a pose: M_i = T(pos_i) R(rot_i) * inverseBind_i and the same
/// as dual quaternions (for DQS, hemisphere-aligned to the root for blending).
void skinningPalette(const SkeletonData& skel, const JointPose& pose,
                     std::vector<fuhgl::math::Mat4>& matrices, std::vector<DualQuat>* dualQuats);

/// @brief Reference skinning on the CPU (LBS) of morphed streams with a palette —
/// validation / CPU fallback; positions and normals only.
void skinMorphedLbs(const MeshStreams& lodMesh, const MorphedMesh& morphed,
                    const std::vector<fuhgl::math::Mat4>& palette, MorphedMesh& out);

} // namespace fuhglgraphics::character
