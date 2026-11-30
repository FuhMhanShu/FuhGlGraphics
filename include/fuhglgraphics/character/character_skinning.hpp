#pragma once

/// @file character_skinning.hpp
/// @brief Character pipeline, step 2: realtime animation — dual quaternion skinning (DQS)
/// and pose-space deformation (PSD, corrective blendshapes) in the vertex shader.
///
/// Per frame (GPU path):
///   1. CPU: clip -> `JointPose` -> `skinningPalette()` -> skin dual quaternions
///      (pose * inverse bind), uploaded to the SkinDQ SSBO.
///   2. Compute `poseDriverComputeShaderGlsl()`: one invocation per driver; the driving bone
///      direction in its parent's frame is rebuilt from the dual quaternions and its dot
///      product with the sculpted pose direction gives the corrective weight
///      w = smoothstep(dotStart, dotFull, dot(bone, poseDir)).
///   3. Vertex shader `skinVertexShaderGlsl()`: reads the morphed bind-space vertex (output
///      of the step-1 morph pass, binding 4), adds the active correctives (vertex-major
///      CSR, half deltas, rest space — before skinning, as PSD requires), then skins with
///      DQS (sign-aligned blend of 4 unit dual quaternions, renormalized: rigid per vertex,
///      no candy-wrapper volume loss) or, on far LODs, with LBS.
/// The CPU functions below are bit-for-bit models of the shaders (tests, CPU fallback).

#include <fuhglgraphics/character/character_asset.hpp>
#include <fuhglgraphics/character/character_morph.hpp>

#include <cstdint>
#include <vector>

namespace fuhglgraphics::character {

// --- pose drivers -----------------------------------------------------------------------

/// @brief Driver weights (one per driver, same order as `drivers`) from the skin dual
/// quaternions of a pose (`skinningPalette()`); exact model of the driver compute shader.
void evaluatePoseDrivers(const std::vector<PoseDriver>& drivers, const SkeletonData& skel,
                         const std::vector<DualQuat>& skinDQ, std::vector<float>& weights);

/// @brief Writes the driver weights into a full morph weight vector (index = driver.target).
void applyDriverWeights(const std::vector<PoseDriver>& drivers, const std::vector<float>& driverWeights,
                        std::vector<float>& morphWeights);

/// @brief FK pose with only the driver joint rotated by `fraction` of its corrective pose
/// (slerp from identity to `localRotation`); fraction 1 = the sculpted pose.
void driverPose(const SkeletonData& skel, const PoseDriver& driver, float fraction, JointPose& out);

/// @brief std430 buffer of the driver pass: per driver 4 x uvec4/vec4 (64 bytes):
///   uvec4 idx  = (joint, child, parent or 0xFFFFFFFF, output slot)
///   vec4  bindJoint = (bind position of joint, dotFull)
///   vec4  bindChild = (bind position of child, 0)
///   vec4  poseDir   = (parent-local pose direction, dotStart)
std::vector<std::uint32_t> packPoseDriversForGpu(const std::vector<PoseDriver>& drivers,
                                                 const SkeletonData& skel);

/// @brief GLSL 4.30 compute shader of the driver pass (local_size_x = 64, bindings: 5 SkinDQ,
/// 9 Drivers, 8 CorrectiveWeights (output); uniform uint uDriverCount at location 0).
const char* poseDriverComputeShaderGlsl();

// --- correctives (vertex shader side) ---------------------------------------------------

/// @brief Vertex-major CSR of the corrective targets of one LOD (entry.w = driver slot, i.e.
/// the index into `asset.poseDrivers`), same half packing as the morph pass.
struct GpuCorrectiveBuffers {
    std::uint32_t vertexCount = 0;
    std::uint32_t slotCount = 0;
    std::vector<std::uint32_t> vertexRange; ///< 2 per vertex
    std::vector<std::uint32_t> entries;     ///< 4 per entry
    std::size_t entryCount() const { return entries.size() / 4; }
};

GpuCorrectiveBuffers packCorrectivesForGpu(const CharacterAsset& asset, std::size_t lod);

/// @brief Morph pass buffers WITHOUT the corrective targets (those run in the vertex shader).
GpuMorphBuffers packBodyMorphsForGpu(const CharacterAsset& asset, std::size_t lod);

// --- skinning vertex stream + shader ----------------------------------------------------

/// @brief Static per-vertex attributes of the skinning VS, interleaved, 32 bytes:
///   offset  0  vec2  aUv        (float32 x2)            location 0
///   offset  8  vec4  aColor     (unorm8 x4)             location 1
///   offset 12  uvec4 aJoints    (uint16 x4, integer)    location 2
///   offset 20  vec4  aWeights   (unorm16 x4)            location 3
///   offset 28  uvec4 aMeta      (uint8 x4, integer: region, material, 0, 0) location 4
/// Positions/normals/tangents are NOT attributes: the VS reads the morphed bind-space
/// vertex by gl_VertexID from the morph pass output (binding 4).
struct SkinVertex {
    float u = 0.f, v = 0.f;
    std::uint32_t color = 0xFFFFFFFFu;
    std::uint16_t joints[4] = {0, 0, 0, 0};
    std::uint16_t weights[4] = {65535, 0, 0, 0};
    std::uint8_t region = 0, material = 0, pad0 = 0, pad1 = 0;
};
static_assert(sizeof(SkinVertex) == 32, "SkinVertex must stay 32 bytes");

std::vector<SkinVertex> packSkinVertices(const MeshStreams& mesh);

/// @brief Vertex shader flags (uniform uint uFlags).
enum SkinFlags : std::uint32_t { SkinDqs = 1u, SkinPsd = 2u };

/// @brief GLSL 4.30 vertex shader: correctives + DQS/LBS + model/view-projection. Uniforms:
/// mat4 uModel (location 0), mat4 uViewProj (location 1), uint uFlags (location 2).
/// Bindings: 4 MorphedVertex, 5 SkinDQ, 6 CorrectiveRange, 7 CorrectiveEntries,
/// 8 CorrectiveWeights. Outputs (to the G-buffer / skin pixel shader of step 3):
/// vWorldPos, vNormal, vTangent (w = handedness), vUv, vColor, flat uvec2 vMeta.
const char* skinVertexShaderGlsl();

/// @brief CPU model of the vertex shader up to model space (no uModel/uViewProj):
/// correctives (if `flags & SkinPsd`) then DQS (`SkinDqs`) or LBS.
void emulateSkinVertexShader(const MeshStreams& mesh, const MorphedMesh& morphed,
                             const GpuCorrectiveBuffers* correctives, const std::vector<float>& correctiveWeights,
                             const std::vector<DualQuat>& skinDQ, std::uint32_t flags, MorphedMesh& out);

/// @brief Plain CPU dual quaternion skinning of morphed bind-space streams.
void skinDqsCpu(const MeshStreams& mesh, const MorphedMesh& morphed, const std::vector<DualQuat>& skinDQ,
                MorphedMesh& out);

/// @brief Blended, normalized dual quaternion of vertex `v` (DQS core; sign-aligned to the
/// first influence).
DualQuat blendDualQuat(const SkinInfluence& s, const std::vector<DualQuat>& skinDQ);

} // namespace fuhglgraphics::character
