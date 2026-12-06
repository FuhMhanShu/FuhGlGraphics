# Character pipeline (AI-free realtime humans, zombies, creatures)

Realtime character assets on top of the G32 generators (`procedural/humangen.hpp`,
`procedural/creaturegen.hpp`). No generative AI: skeleton transforms, SDF projection, linear
algebra and PBR only. Target: 60+ FPS, LOD0 ~30–50k vertices.

| Step | Content | Status |
|------|---------|--------|
| 1 | Asset data layout, blendshape morphing (CPU SIMD + GLSL compute), joint retargeting | done |
| 2 | Vertex shader: dual quaternion skinning + pose-space correctives | done |
| 3 | Skin pixel shader (wrinkles, detail normals, dual-lobe GGX) + eye shader | done |
| 4 | Separable SSSS post pass + LOD control | done |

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

## Step 3

Headers: `character/character_shading.hpp` (pixel shaders, uniform blocks, CPU mirrors),
`character/character_textures.hpp` (procedural maps, BC4/BC5/BC7 encoders).

**Outputs for step 4.** Both pixel shaders write `oDiffuse` (diffuse radiance, alpha = SSS
strength; 0 for eyes, hair, bone) and `oSpecular` (never blurred by SSSS).

**Why per-vertex masks.** The generated mesh has no unique UV atlas (the cylindrical unwrap
overlaps limbs), so the low-frequency maps live on the dense LOD0 vertices: wrinkle zone
masks (2 × RGBA8: forehead, glabella, nasolabial L/R, crow's feet L/R, chin), cavity
(curvature), ambient occlusion (SDF cone AO), translucency (inward thickness: ears, nose
wings, fingers) and a roughness offset (glossy lips, wet wounds, matte scalp) — a second
12-byte vertex stream (`SurfaceVertex`). High-frequency maps are tiling textures:

| Map | Format | Mapping |
|-----|--------|---------|
| Detail normal (pores + micro grooves) | BC5 | triplanar in bind space (sticks to the skin in any pose) |
| Wrinkle normal (creases) | BC5 | head-space plane, rotated per zone (forehead horizontal, glabella vertical, nasolabial along the fold, crow's feet fanning) |
| Iris albedo (fibers, collarette, crypts, limbal ring, pupil) | BC7 sRGB | iris plane |
| Iris height | BC4 | parallax occlusion mapping |

All four are generated procedurally (periodic Worley/value noise, integer wave vectors →
seamless tiling) and compressed by our own encoders (BC4/BC5 8-value mode, BC7 mode 6 with
principal-axis endpoints and p-bit search; round-trip PSNR > 34 dB normals, > 30 dB iris).

**Skin shader.** Wrinkles: mask × expression weight (`wrinkleWeights()` maps the morph
weights through `MorphTargetInfo::wrinkleChannel`) blends the crease normal; creases raise
roughness and deepen the cavity. Detail normals: whiteout-blended triplanar, faded by camera
distance (2 → 10 m) and by the sampled mip (`textureQueryLod`, 3 → 6). The bind-space normal
perturbation is moved to world space with the per-vertex skin rotation (`vSkinRot` from the
VS). Dual-lobe GGX (broad 0.48 + sharp oily 0.22, mix 0.15, correlated Smith, Schlick
F0 0.028); cavity × AO specular occlusion (Lagarde), analytic environment BRDF (Karis),
hemisphere ambient, red-heavy back-light transmission on thin parts; wet zombie wounds.

**Eye shader.** Dedicated eyeball spheres per LOD (rigidly bound to the eye joints, they
follow every body morph rigidly) replace the few lid-opening vertices of the body mesh;
`splitByMaterial()` builds a skin range and an eye range of the index buffer. In eye space
(unit sphere, +Z = gaze): the view ray is refracted at the cornea (IOR 1.376) and hits the
iris below the limbus plane; POM marches the iris height (12 steps + linear refinement);
the cornea is a clear GGX coat over the whole eye; the iris is lit with the iris-plane
normal, the sclera with the sphere normal; limbal blend; tearline/lid AO from the baked AO;
zombie milkiness clouds iris and yellows the sclera.

**Screenshot** (`examples/character_screenshot`, headless llvmpipe, real GPU path: morph
compute → PSD driver compute → DQS/PSD vertex shader → skin/eye pixel shaders → ACES
composite; SSSS since step 4):

![Portrait: LOD0, smile + brow raise](../images/character_portrait.png)
![Lineup: woman (idle), man (walk, Weight + Muscle), zombie (attack, JawOpen, Decay), creature (walk) at LOD1](../images/character_lineup.png)

**Permutations.** `skinFragmentShaderGlsl(lod.features)` / `eyeFragmentShaderGlsl()` compile
only what the LOD uses (FEATURE_SSS, FEATURE_DETAIL, FEATURE_WRINKLES, FEATURE_DUAL_LOBE,
FEATURE_EYE_POM). The shader test compiles all permutations and links each with the VS.

## Step 4

Header: `character/character_ssss.hpp`.

**Separable SSSS** (after Jimenez et al. 2015). The skin pixel shader writes the diffuse
radiance with the scatter width in alpha (`width / 0.025 m`, 0 for eyes, hair, bone and LODs
without `LodSsss`) and the world normal into a third target. Two 1D passes (horizontal,
vertical, `ssssFragmentShaderGlsl(N)`, 17 or 25 samples):

- kernel (`computeSsssKernel`): skin diffusion profile as a sum of 5 Gaussians (variances
  0.0484 … 7.41 mm²) with per-channel falloff (1.0, 0.37, 0.3: red scatters furthest),
  quadratically spaced offsets (dense near the center), weights = profile × sample area,
  normalized per channel, blended with the identity by the per-channel strength
  (0.48, 0.41, 0.28);
- footprint: world scatter width projected at the pixel's linear depth
  (`0.5 · projScale · width / depth`, x divided by the aspect);
- weighting: samples across depth steps (|Δz| > width / 2), on differently oriented surfaces
  (normal similarity smoothstep 0.5 → 0.9) or on non-scattering pixels contribute the
  center color — no bleeding into hair, eyes, clothes or the background;
- specular is added after the blur (composite).

![Without / with separable SSSS](../images/character_ssss_compare.png)

**LOD control** (`updateCharacterLods`): per character the distance band with hysteresis
(8 % past a band edge before switching, both directions — no popping), the projected screen
size (`radius / (distance · tan(fov/2))`: below 6 % of the screen height SSSS is off, below
12 % also detail normals, wrinkles and iris POM), a per-frame vertex budget (the farthest
characters are coarsened first) and the resulting feature mask that selects the shader
permutations. `LodFrame::ssssPassNeeded` skips both SSSS passes when no visible character
scatters. Default bands: LOD0 < 4 m, LOD1 < 10 m (all features), LOD2 < 25 m (no SSSS /
detail / wrinkles / POM), LOD3 < 60 m (DQS only), LOD4 beyond (LBS, base shading).

## Head region at fine resolution

Faces need ~1 mm geometry (lid margins, lip contour, alar rims, auricle), the body does not.
`refineHeadRegion()` meshes the head region separately (`CharacterBakeOptions::headResolutions`,
default 220 / 120 / 0 / 0 / 0 → ~1.2 mm voxels on LOD0) and `stitchRegionMesh()` sews it into
the body: both meshes are clipped exactly at a plane through the neck (0.2 head heights below
the chin, new vertices on the cut edges, attributes interpolated), each side must then have
exactly one boundary loop on the plane, and the two loops are zippered with shortest-diagonal
triangles into one closed, consistently oriented 2-manifold (tested: no boundary edges, no
duplicated directed edges). Everything downstream (skin weights, morph targets, correctives,
regressor, masks) works on the stitched topology unchanged.

`sampleFieldAdaptive()` (marching cubes input) evaluates a coarse lattice first and samples
exactly only the coarse cells the surface may pass through (|d| < 2.5 × cell diagonal),
trilinear elsewhere — identical signs (identical mesh) at ~1/3 of the time; the head region
at 1.2 mm stays affordable (adult human with head refinement: ~4 s per LOD0 surface).

Face construction fixes found with the fine mesh:

- every child of the head used to get a link capsule starting at the head center with the
  full head radius — a sphere of half a head height inside every head (the egg/ball look and
  the crease lines across the cheeks). Head children are never linked now; former link
  children are marked `SkeletonNode::structural` (unlinked, but still a body volume carved by
  the sockets instead of an overlay united after the carving — as overlays they had closed
  the eye openings with a 2 mm skin film);
- a `faceMass` volume (soft tissue between brows and jaw) replaces that sphere;
- overlays blend with a distance-weighted radius (no kinks where two features meet);
- anatomical mouth (central tubercle + tapering lateral parts, fuller two-lobed lower lip,
  carved mouth slit), auricle with helix rim, scapha, lobe and concha, standing off ~25°;
  nose wings linked to the tip (alar rim);
- strand hair: tapered tips, thinner, more strands; short hair lies down.

Before / after (same seeds):

![before](../images/character_faces_before.png)
![after](../images/character_faces.png)

## Skeleton-first human anatomy (work in progress)

Humans (`HumanBlueprint::anatomical = true`, default) are modelled like in a sculpting
workflow: **skeleton → muscles → fat → skin** (`src/procedural/human_anatomy.cpp`,
`addHumanAnatomy()`).
Order of work for every change: rig joints/bones (animation) → bone tissue → muscles →
fat/skin → hair; fix a shape on the layer that causes it.

- **Tissue nodes**: `SkeletonNode::layer` (`TissueLayer::Skeletal` subcutaneous bone,
  `DeepBone`, `Muscle`, `Fat`). They are not rig joints: `Skeleton::finalize()` sorts them
  after the joints, `Skeleton::jointCount()` bounds rig, skinning and glTF export, and
  `prim.skinJoint` names the joint that skins them. `applyPose()` moves them rigidly with
  their parent joint.
- **Stage 1 bones**: S-curved spine (24 vertebrae), 10 rib pairs, sternum, clavicles,
  scapulae, pelvis, limb bones, hand/foot bones, skull with orbits and nasal aperture.
- **Stage 2 muscles**: fusiform capsules (`SkeletonNode::tendon` = end/belly radius ratio)
  for deltoid, arm, chest, back, abdomen, hip, thigh, calf, neck and jaw muscles, plus core
  volumes (rib cage, abdomen, pelvis) that hold the blueprint silhouette.
- **Fat**: breasts, belly, female hip/buttock/thigh pads.
- **Skin**: smooth hull over muscles + subcutaneous bones + fat (`Anatomy::tissueSkinK`),
  limbs blended per side with a smaller radius, then `fatThickness`. The sculpted head
  (face, ears, eyes) is unchanged.
- **Views**: `Anatomy::view` = `Skin` / `Muscles` / `Skeleton`; `paintAnatomyView()` colors
  bone/muscle/tendon; `HumanLook::nude` paints the whole skin. The screenshot example renders
  triptychs: `fuhglgraphics_character_screenshot <prefix> anatomy`.

**Silhouette matching** (`tools/silhouette/`): `reference/` holds the reference sheets
(man/woman, front/left/back/right/oblique, A-pose). `silhouette_profile.cpp` samples the skin
SDF of the generated human in the same pose (arms ~40°, legs ~4° apart) and prints front/side
occupancy; `compare.py` measures widths/depths per height fraction like on the sheets and writes
overlays (red both, blue model only, grey reference only). Build the profiler against
`libfuhglgraphics.a` + `libfuhglcore.a` (C++17). Current state: crotch height, leg/arm
positions and the front widths of waist and hips are within ~0.01–0.02 H; the torso is still
~0.02 H too deep (side view), calves ~0.01 H thick; the lower belly recedes to the pubis (no box
edge at the groin), softer limb/bone blends.

Muscle bellies use a zero-slope fusiform profile (no crease lines where a muscle ends);
hands get per-finger flesh segments (palm ray + three phalanges, thumb with thenar), the
wrist/hand joints no longer add blobs. Feet likewise: the ankle/toe/heel joint blobs are
replaced by foot flesh (ankle capsule, heel pad, three sole rays to a wide ball, instep, five
toes with the big toe medial). `FUHGL_ANATOMY_CLOSE="<fy>,<fx>,<dist>[,<yaw>]"` renders a
close-up (yaw in radians, 1.5708 = side view) in the anatomy screenshot.

**Head matching** (`tools/silhouette/reference_head/`, `head_profile.cpp`, `head_compare.py`):
front and side head silhouettes normalized to head height (top .. chin). In tissue bodies the
sculpted head (part Head/Hair prims) is its own SDF channel: it gets no subcutaneous fat offset
(that made ears, nose and skull ~8 mm thicker all round) and joins the neck tissue with
0.6 x the skin blend radius. Skull narrower/shallower with a fuller crown, ears close to the
head (top at the brows, lobe at the nose base), slimmer neck (sternocleidomastoid origin
closer to the midline). Current state: skull width/height within ~0.02 head heights; side
depth ~0.05 too deep (male), neck ~0.05 too wide in front.

Face layout from the reference fronts (fraction of head height from the top): brows 0.42,
eyes 0.51, nose base 0.67, mouth line 0.79; interpupillary 0.28, nose 0.155 and mouth 0.22
wide. Brows, eyes, cheekbones, cheeks, nasion and brow ridge sit relative to the eye line
(`ey`), ears with their top at the brows. Lips stand out of the profile, chin projects,
smaller jaw angles. Measured on the baked male: brows 0.41, eyes 0.505, nose base 0.65,
mouth 0.77. `character_screenshot <prefix> faces` renders bald head close-ups (front, side,
3/4) of the baked man/woman (`FUHGL_FACE_DIST` = camera distance in m).

**Open points (next steps)**: remaining crease at the outer thigh, shoulder/trapezius
still lumpy, chest seam on the female breast; face: lip shapes still soft (no crisp
vermilion border / cupid's bow), ear lobes flare a little, jaw line under the chin not crisp.
(Fixed: eye bags = the lower lid shell stood 6-9 mm proud of the eyeball, now thinner and set
back; the socket carve is no wider than the lids; the lip paint stays on the lip bodies;
cheekbones sit lateral of the eyes.) Head refinement is skipped for one lineup character
(zombie: a second loop in front of the neck at the cut plane, pre-existing).

### Sexual dimorphism (adult averages)

`deriveHumanBlueprint` and the face builder blend sex traits with puberty (`ma`/`fe` weights,
0 before puberty): male - wider shoulders than hips, larger rib cage, thicker neck, larger hands
and feet (+3.5 %), brow ridge, sloping forehead, square broad chin, gonion lower and wider,
larger nose, thinner lips, lower straight brows; female - hips >= shoulders, narrow waist,
breasts, smaller hands/feet (-4.5/-5 %), vertical forehead, tapered jaw, small rounded chin,
smaller nose, fuller lips, arched higher brows, eyes +4 %. The anatomy skull follows
(supraorbital ridge, mastoid, jaw angle, orbit shape, mental protuberance; pelvis width comes
from the hip width). Individuals vary; these are averages.

Reference sheets: `fuhglgraphics_character_screenshot <prefix> sheet` writes
`<prefix>_sheet_{m,f}_{front,side,back}.png` - orthographic (same scale), A-pose (bind pose),
nude, bald, white background, soft even lighting without shadows.

Lips: the vermilion border is painted from an analytic outline (upper border with two
cupid's-bow peaks and a centre notch, lower border an arc, both scaled by lip fullness); the
lip prims only bound it. Lip geometry stays smoothly blended (crisp blends showed the single
lip blobs, separate philtrum blobs left crease lines). Per-vertex paint still steps the border
at ~1 mm.

### Body measurement sheet (Koerper_Bauanleitung)

`tools/silhouette/bauanleitung_compare.cpp` poses the arms to the sheet's 40 deg A-pose and
prints joints, trunk half widths/depths and limb radii scaled to the sheet stature;
`bauanleitung_compare.py <Koerper_Masse.json> m.txt f.txt` tabulates them against the JSON.
`bauanleitung_overlay.py <sheet dir> <dir>` overlays `silhouette_profile m|f 0.698 0` (absolute arm angle) on the
`*_3_Oberflaeche_{vorne,links}` views. Measuring note: the skin SDF leaves the bones out, so
limb extents are taken as the last inside point before a gap. After matching: head, neck,
shoulder, elbow, wrist, hip within ~2 cm; knees ~3 cm low; trunk rows at shoulder height include
the arms. Follow-up (layer by layer): knee/ankle heights and neck/head depth in the joints, C7
in the skeleton, soleus/Achilles in the muscles. Female waist (cause found per layer: the front silhouette is the widest
point over all depths, and there the rib cage, latissimus/serratus and a high gluteus medius
stuck out - not the skin): narrower female chest blueprint (0.182 H), a conical cage (lower
ribs up to 16 % narrower), latissimus/latWing/serratus follow it, ilium and gluteus medius
sit lower (hip curve peaks at the trochanters); female hips 0.245 H. Waist now +1.2 cm, hips
within 1 cm, lower ribs +2.4 cm (the sheet's cage is very slim; narrower would be
unanatomical). Muscle layer: a lumbar mass (thoracolumbar fascia / quadratus lumborum) fills
the lower back - the midline had sunk ~6 cm above the sacrum and the buttocks began with a
step. Remaining: lower legs ~1 cm deep from the skin hull; upper chest ~1 cm deep in
front.

### Skin after the measurement sheet (loft)

Humans no longer get their skin from the muscle hull plus a fat offset. `addHumanSheetSkin`
(`human_sheet.cpp`) builds it the way `Anleitung_fuer_die_KI.md` describes: the trunk is a loft
of the sheet's `rumpf_profil` cross sections (superellipse, exponent 2.3; monotone cubic between
rows; three tapering neck rows above), arms and legs are round tubes with the `glieder` radius
profiles along shoulder-elbow-wrist / hip-knee-ankle, and the transitions from the surface views
(trapezius slope, buttocks, breasts) are `TissueLayer::Skin` shapes blended softly in. Hands and
feet still come from the tissue body. Woman/man sheets are mixed by sex x puberty (children =
average); heights map through the joints, widths/depths/radii scale by the blueprint's proportions
relative to the neutral adult of that sex. Posing maps a point back to rest per spine segment.

### Voxel comparison with the measurement sheet

`tools/silhouette/voxel_body.cpp` voxelizes the body (skin SDF, A-pose, sheet scale, 1 cm);
`voxel_hull.py <sheet dir> Mann|Frau <bin> <prefix>` builds the voxel target - intersection of
the extruded silhouettes of the front, left and 45 deg views (visual hull), the trunk tightened
to the JSON superellipse cross sections - and prints IoU, volumes and the over/under volume per
5 cm band, plus front/side projections and horizontal slices. `voxel_fit.py` runs a bounded
(+-15 %) coordinate search on the blueprint proportions. The unbounded fit traded parameters
against each other (male chest width x1.9 with the waist x0.5) and the bounded one gained
only ~0.02 IoU - the visual hull overestimates concave regions and arms, so it serves as a
measurement, not as an automatic fit. Fixes from it, layer by layer: chest depth and waist
(blueprint, both sexes); shoulder joints 0.025 H below the shoulder line, behind the trunk
centre, narrower (sheet joints now within 0.2 cm); neck joint z -0.012 m; acromion 2 cm above
the joint, sternum top and clavicle heads further back, C7 over the neck centre (skeleton);
trapezius slope lower, upper / lower trapezius thinner, upper chest further back (muscles).
IoU woman 0.64 -> 0.67, man 0.65 -> 0.67; shoulder top and neck profile within 1-2 cm.

### Monster references (Zombie, Daemon, Daemon mit Fluegeln)

`character_screenshot <prefix> monsters` renders the three monster references as A-pose sheets
(front, left, back, 45 deg; `FUHGL_MONSTER=zombie|demon|demonw` for one). The demon is the
fantasy mode `HumanMode::Demon` (`HumanModeParams::wings` for the winged one), built in the
layer order:

1. joints: tail chain off the pelvis (8 rig joints), wing joints off the chest (root, wrist,
   outer corner, three ribs, claw) - all rig joints, so tail and wings move with the body;
2. skeleton: horns from the forehead (keratin-coated bone, positions on the eye line);
3. muscles: heavy V build - muscle layer and the lofted skin (`scaleLoft`: arm tubes, chest
   cross sections; warrior / vampire now reach the loft the same way);
4. skin: pointed ears, back spines, finger claws, hooves instead of feet (foot tissue off),
   fangs, the wing membrane (`Skeleton::membranes`: triangle fan over the posed wing joints,
   ~1 cm thick) and loose shorts (`addHumanPants`, skin-layer tubes per leg);
5. hair: none.

Look: deep red marbled skin, yellow slit-pupil eyes, dark ragged shorts with a belt
(`Clothing::Pants`: legwear between `waistBand` and a jagged `hem`), dark keratin, dark red
membranes. The zombie follows its reference with the same pants: bare torso, dark trousers
torn off at mid-shin, greener skin. `CharacterBakeOptions::mode` bakes any fantasy mode into
a character asset (all morph targets, look, gait); the MCP tool takes `mode: "demon"` and
`wings`.

### Bind pose (A-pose) and clip posture

Rig joints are built in the rigging A-pose of the measurement sheet: arms 40 deg from
vertical (`kHumanArmPoseRad`). Bind meshes, skinning weights and correctives are made there,
so arm and flank skin stay separate. The clips are authored on a posture skeleton with the
arms lowered to `kHumanArmRestRad` (`humanArmRestPosture`; zombies raise their arms from it),
so idle/walk/run show relaxed arms.
