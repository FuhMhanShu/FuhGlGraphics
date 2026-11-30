# Character pipeline (AI-free realtime humans, zombies, creatures)

Realtime character assets on top of the G32 generators (`procedural/humangen.hpp`,
`procedural/creaturegen.hpp`). No generative AI: skeleton transforms, SDF projection, linear
algebra and PBR only. Target: 60+ FPS, LOD0 ~30–50k vertices.

| Step | Content | Status |
|------|---------|--------|
| 1 | Asset data layout, blendshape morphing (CPU SIMD + GLSL compute), joint retargeting | done |
| 2 | Vertex shader: dual quaternion skinning + pose-space correctives | done |
| 3 | Skin pixel shader (wrinkles, detail normals, dual-lobe GGX) + eye shader | open |
| 4 | Separable SSSS post pass + LOD control | open |

## Step 1

Headers: `character/character_asset.hpp` (data), `character/character_morph.hpp` (runtime),
`character/character_bake.hpp` (generators → asset).

**Data layout (DOD).** Per LOD one topology (`MeshStreams`): positions/normals as SoA
64-byte-aligned float streams (morph hot path), tangents/uv/color/skin (4× uint16 joint +
unorm16 weights summing to exactly 65535)/material/region as AoS. Morph deltas are
target-major (`MorphDeltas`): targets touching > 35 % of the vertices are *dense* (SIMD axpy,
no index), the rest *sparse* (sorted vertex indices, scatter). Skeleton as SoA with bind
positions, inverse bind matrices and inverse bind dual quaternions. Material map descriptors
(BC7 albedo/masks, BC5 normals/detail/wrinkle normals, BC4 iris height) + skin/eye/zombie
shading parameters. LOD feature bits (SSSS, detail normals, wrinkles, iris POM off beyond
10 m; dual lobe/expressions/PSD off beyond 25 m; DQS off beyond 60 m).

**Shared-topology morph targets.** The base is meshed once per LOD (marching cubes of the
anatomy SDF). A body target (taller, heavier, thinner, muscular, older, other sex, jaw, brow
ridge, zombie decay, creature mass/fat/legs/neck/head) is another blueprint → another
skeleton + SDF. Each base vertex is mapped with its 4 skin weights through per-joint affine
bone maps (bone-axis rotation, axial stretch, radial scale; per-axis ellipsoid scale for
joints without a bone), then Newton-projected onto the target zero level set
(`p -= f ∇f / |∇f|²`, step-limited). Delta = `p_target − p_base`, normal delta from the
target SDF gradient. Facial expressions (JawOpen, SmileL/R, Frown, BrowRaise, BlinkL/R) are
analytic displacement fields around skeleton landmarks and carry their wrinkle-mask channel.

**Morphing.** `V = V_base + Σ w_i ΔV_i`, `N = normalize(N_base + Σ w_i ΔN_i)`, tangent by
Gram-Schmidt. CPU: active-weight list, SSE2/AVX2+FMA/NEON axpy, independent vertex ranges
for a job system. GPU: `packMorphsForGpu()` → vertex-major CSR with half-float deltas (16 B
per entry), shader `morphComputeShaderGlsl()` (GLSL 4.30, one thread per vertex, no atomics),
CPU emulation `emulateGpuMorph()` for tests.

**Joint retargeting.** Sparse linear regressor per joint (K nearest vertices, Gaussian ×
skin-weight prior, weighted minimum-norm correction so `Σa = 1` and `Σ a V = J_bind`
exactly). Because it is linear, `J(w) = J_base + Σ w_i ΔJ_i` with `ΔJ_i` precomputed; then
inverse binds / dual quaternions are rebuilt. Clips are replayed with the new bone offsets
(`sampleRetargetedClip`: rotations kept, translation offsets scaled by the hip height).

**Skeleton + animation for every creature.** Humans and creatures: `idle`, `walk`, `run`.
Zombies (human and creature): bind pose with hanging arms (clean skin weights), the
outstretched arms / head loll / lunge live in `idle`, `walk` (limping shamble) and the
one-shot `attack`; `Decay` is a continuous morph target on the zombie topology. The root
joint takes its rotation from the neck direction, so leans rotate the chest instead of
shearing it.

**Numbers** (adult human, default options, 4 cores): bake 5.7 s; LOD0 44.5k vertices,
LODs 21k / 9.7k / 4.2k / 1.7k; CPU morph LOD0 with 3 active targets 0.57 ms (SSE2);
retarget ~1 µs; GPU morph buffers LOD0 7.9 MB.

## Step 2

Header: `character/character_skinning.hpp`. Shaders (GLSL 4.30, all compiled offline by the
`fuhglgraphics_character_shaders` test when `glslangValidator` is installed):

| Shader | Purpose |
|--------|---------|
| `morphComputeShaderGlsl()` | step 1 body/face/expression morphs → binding 4 (cached until weights change) |
| `poseDriverComputeShaderGlsl()` | one invocation per PSD driver → corrective weights (binding 8) |
| `skinVertexShaderGlsl()` | correctives (rest space) + DQS (far LODs: LBS) → G-buffer varyings |

**Per frame.** Clip → `JointPose` → `skinningPalette()` (skin dual quaternions = pose ×
inverse bind, hemisphere-aligned) → driver pass → vertex shader. The VS reads the morphed
bind-space vertex by `gl_VertexID` from the morph pass output, so the morph pass only runs
when sliders/expressions change, while PSD and skinning run every frame. Static attributes
are one 32-byte interleaved stream (`SkinVertex`: uv, RGBA8 color, uint16 joints, unorm16
weights, region/material).

**DQS.** Kavan's dual quaternion linear blending: the 4 unit dual quaternions are
sign-aligned to the first influence, blended and renormalized → a rigid transform per
vertex. A 150° forearm twist keeps the elbow radius (test: DQS ≥ 97 % of the rest radius,
LBS collapses); normals and tangents are rotated by the blended real part.

**PSD.** One driver per corrective target: weight = `smoothstep(dotStart, dotFull,
dot(bone, poseDir))`, with `bone` = joint → primary child in the parent's frame (dot product
of the bone vectors, no Euler angles). Humans: elbow flexion (+ analytic biceps bulge), knee
flexion, shoulder flexion and abduction (the raised zombie arms drive them), hip flexion,
per side. Creatures: every knee/elbow bends further in its rest plane. Bake: the bind mesh
is DQS-skinned into the driver pose, the region around the joint is Newton-projected onto
the *posed anatomy SDF* (volume-preserving ground truth: muscle/skin blending around the bent
joint), the difference is rotated back into rest space with the inverse per-vertex dual
quaternion. Correctives exist on LODs with `LodPsd` only and never move joints.

Mean distance of the skinned skin to the posed anatomy surface (adult human, LOD0):

| Driver | LBS | DQS | DQS + PSD |
|--------|-----|-----|-----------|
| knee flex 109° | 6.36 mm | 4.34 mm | 0.03 mm |
| hip flex 80° | 4.37 mm | 3.31 mm | 0.26 mm |
| shoulder flex 86° | 7.96 mm | 5.59 mm | 2.16 mm |
| shoulder abduct 80° | 7.86 mm | 7.43 mm | 2.84 mm |
| elbow flex 100° | 3.66 mm | 2.74 mm | 1.15 mm (incl. intended biceps bulge) |

Cost: 33k corrective entries (16 B each) on LOD0; 52 % of the vertices carry ≥ 1 entry,
the VS loop skips zero weights. Bake time incl. correctives 6.2 s.
