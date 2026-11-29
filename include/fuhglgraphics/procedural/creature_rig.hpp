#pragma once

/// @file creature_rig.hpp
/// @brief G32 rigging: turns the skeleton graph of any procedural creature/human/zombie into
/// a skinnable rig — joint hierarchy + inverse bind matrices, per-vertex skin weights for the
/// generated surface, joint rotations solved from positional poses (`creatureGaitPose`),
/// baked keyframe clips (G6 `anim::AnimationClip`) and an animated, skinned glTF (.glb)
/// export. With the rig the mesh is generated ONCE in the bind (rest) pose and deformed per
/// frame by linear blend skinning (CPU `anim::skinMeshCpu` or G14 `anim::GpuSkinner`)
/// instead of re-meshing the SDF for every pose.
///
/// Conventions:
/// - one joint per skeleton node, same index and name; joint space = mesh space (the
///   generated surface's object space), rest rotations are identity, so the inverse bind
///   matrix of joint i is translate(-restPos_i);
/// - a joint's rotation comes from its *bone*: the shortest-arc rotation that maps the rest
///   direction to the posed direction of its primary child (knee -> ankle, shoulder ->
///   elbow, tail_k -> tail_k+1, ...); joints without a bone (root torso, head, eyes, ears)
///   inherit their parent's rotation;
/// - skin weights: a vertex is bound to the joints of its nearest primitives — an ellipsoid
///   to its own node, a link capsule to the parent node (the segment the parent's bone
///   rotates) — with exponential falloff over `blendWidth`, max 4 influences, restricted to
///   joints within 2 hops of the nearest joint (no bleeding between neighbouring limbs).

#include <fuhglgraphics/anim/animation.hpp>
#include <fuhglgraphics/procedural/creaturegen.hpp>

#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

/// @brief Joint hierarchy of a skeleton (parallel to `Skeleton::nodes`).
struct CreatureRig {
    std::vector<std::string> names;
    std::vector<int> parents;                       ///< -1 = root
    std::vector<fuhgl::math::Vec3> restPos;         ///< bind pose joint positions (mesh space)
    std::vector<int> primaryChild;                  ///< bone direction child, -1 = inherit
    std::vector<fuhgl::math::Mat4> inverseBind;     ///< translate(-restPos)
    std::size_t jointCount() const { return names.size(); }
};

/// @brief Builds the rig of a finalized skeleton (rest pose = `skel.worldPos`).
CreatureRig buildRig(const Skeleton& skel);

/// @brief World (mesh-space) joint transforms of one pose.
struct RigPose {
    std::vector<fuhgl::math::Vec3> pos;
    std::vector<fuhgl::math::Quat> rot;
};

/// @brief Solves joint rotations for joint positions (e.g. from `creatureGaitPose`).
/// `jointPositions` empty -> rest pose.
RigPose solveRigPose(const CreatureRig& rig, const std::vector<fuhgl::math::Vec3>& jointPositions);

/// @brief Skinning palette in mesh space: M_i = T(pos_i) * R_i * T(-rest_i) — upload to
/// `anim::GpuSkinner::uploadPalette()` or pass to `anim::skinMeshCpu()`.
std::vector<fuhgl::math::Mat4> rigPalette(const CreatureRig& rig, const RigPose& pose);

/// @brief Per-vertex skin weights (4 joints + 4 normalized weights per vertex) for a mesh
/// generated from `skel` in its rest pose. `blendWidth` = falloff distance of the weights
/// (world units; ~0.35 * Anatomy::skinBlendK gives soft but stable joints).
anim::SkinWeights computeSkinWeights(const fuhgl::render::MeshData& mesh, const Skeleton& skel,
                                     float blendWidth);

/// @brief Bakes one gait cycle (duration 1 / gait.cycleHz) into a keyframe clip: one TRS
/// channel per joint (local translation + rotation relative to the parent joint, the root
/// in mesh space), `frames` keys + the closing key (loops seamlessly). Channel node names =
/// joint names, so `anim::AnimationPlayer` can drive scene nodes named like the joints.
anim::AnimationClip bakeGaitClip(const Skeleton& skel, const CreatureRig& rig, const Gait& gait,
                                 int frames = 24, const std::string& name = "walk",
                                 const TerrainFn& terrain = {});

/// @brief Evaluates a baked clip at `time` back into a world RigPose (forward kinematics over
/// the local TRS channels) — the runtime path when no scene nodes are used.
RigPose sampleClipPose(const CreatureRig& rig, const anim::AnimationClip& clip, float time);

/// @brief Material of the exported mesh.
struct RigExportMaterial {
    fuhgl::math::Vec3 baseColor{1.f, 1.f, 1.f}; ///< multiplied with the vertex colors (COLOR_0)
    float roughness = 0.6f;
    float metallic = 0.f;
};

/// @brief Writes a skinned, animated glTF 2.0 binary: mesh (POSITION/NORMAL/COLOR_0/
/// TEXCOORD_0/JOINTS_0/WEIGHTS_0 + indices), one node per joint (rest TRS), a skin with the
/// inverse bind matrices and one animation per clip (LINEAR translation/rotation samplers).
/// Round-trips through `io::loadGltf` (skins + animations) and opens in Blender & co.
bool exportRiggedGlb(const std::string& path, const fuhgl::render::MeshData& mesh,
                     const anim::SkinWeights& skin, const CreatureRig& rig,
                     const std::vector<anim::AnimationClip>& clips,
                     const RigExportMaterial& material = {}, std::string* err = nullptr);

} // namespace fuhglgraphics::procedural
