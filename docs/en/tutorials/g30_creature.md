# Tutorial G30 — Procedural creatures (skeleton + SDF → mesh + baked skin)

> 🇩🇪 **Deutsche Version:** [docs/de/tutorials/g30_creature.md](../../de/tutorials/g30_creature.md)

**Goal:** generate complete 3D creatures (quadrupeds, reptiles) procedurally with
`procedural/creature.hpp`. Pipeline: a `Skeleton` graph (nodes = position/radius/`BodyPart`)
is baked into world-space SDF primitives (one ellipsoid per node + one tapered capsule per
parent link, each with a broadphase AABB — linear, cache-friendly evaluation). `creatureSdf()`
joins them with the G29 `sdf::smoothMin` (organic muscle/skin transitions) and modulates the
field with G24 simplex fBm (scales/ribs/folds directly in the geometry). `meshCreature()`
meshes it with the G25 marching cubes, computes analytic normals from the SDF gradient
(finite differences), per-vertex curvature (SDF Laplacian) into the vertex color channel and
a seamless cylindrical UV unwrap. `bakeCreatureMaps()` bakes albedo + tangent normal maps
from 3D object-space noise (worley scale cells, stripes, belly). Pure CPU, deterministic.

> Note on "shader texturing": FuhGLCore is a pinned external dependency, so the lighting
> shader can't be extended with a triplanar path. Instead the maps are baked on the CPU from
> 3D object-space noise at the reconstructed surface point of every texel (seamless in u),
> and the engine's G-buffer pass already multiplies the vertex color into the albedo
> (`albedo = uAlbedo * vColor [* map]`), so the curvature channel automatically darkens
> creases and brightens ridges at render time.

## Usage

```cpp
#include <fuhglgraphics/procedural/creature.hpp>

using namespace fuhglgraphics::procedural;

// preset skeletons: dog-like quadruped / lizard-like reptile
Skeleton skel = makeQuadruped();          // or makeReptile()

CreatureParams pr;
pr.seed = 21u;
pr.smoothK = 0.22f;                       // smooth-min blend radius
pr.detailAmp = 0.02f;                     // geometry noise (folds) amplitude
pr.detailFreq = 6.f;
pr.scaleFreq = 5.5f;                      // baked scale-cell frequency
pr.bodyColor = {0.48f, 0.38f, 0.24f};     // palette: body / belly / accent(stripes)
pr.bellyColor = {0.78f, 0.70f, 0.55f};
pr.accentColor = {0.30f, 0.16f, 0.10f};

// mesh: marching cubes + gradient normals + curvature in the color channel + cylindrical UVs
const CreatureMesh cm = meshCreature(skel, pr, /*resolution=*/80, {1.f, 1.f, 1.f});
// cm.mesh: color channel = curvature shade (concave creases darker), uv = cylindrical unwrap

// bake albedo + normal maps (RGBA8, size x size), seamless in u
const CreatureMaps maps = bakeCreatureMaps(skel, pr, 256);

// upload + place (needs a GL context)
fuhgl::render::Mesh mesh;
mesh.setMeshData(cm.mesh);
fuhgl::Texture albedoTex(fuhgl::Texture::Target::Tex2D), normalTex(fuhgl::Texture::Target::Tex2D);
albedoTex.bind();
albedoTex.setImage2D(0, fuhgl::gl::GL_RGBA8, maps.size, maps.size, fuhgl::gl::GL_RGBA,
                     fuhgl::gl::GL_UNSIGNED_BYTE, maps.albedo.data());
albedoTex.generateMipmap();                       // needed for LINEAR_MIPMAP_LINEAR
albedoTex.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR_MIPMAP_LINEAR);
albedoTex.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
albedoTex.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_REPEAT);   // seamless u
albedoTex.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
// ... same for normalTex with maps.normal ...

auto& e = node.attach<scene::MeshComponent>().addMesh(&mesh);
e.albedo = {1.f, 1.f, 1.f};        // vertex color (curvature) * baked albedo map
e.albedoTexture = &albedoTex;
e.normalMap = &normalTex;
e.roughness = pr.roughness;
```

Custom skeletons: `skel.addNode(name, parent, offset, radius, ellipsoid, BodyPart, blend)` —
parents before children; body axis = +Z (head forward), up = +Y. `BodyPart` values:
`Torso, Neck, Head, Jaw, LegUpper, LegLower, Foot, Tail, Horn, Fin`.

## Demo + result

`examples/creature_screenshot` — a quadruped and a reptile on a G24-noise terrain, each with
baked scale/stripe/belly maps + normal map, curvature vertex colors, emissive amber eyes
(bloom), dusk sun with CSM shadows + god rays, sky cubemap + IBL, SSAO, volumetric fog, bloom,
TAA + upscale + ACES:

```bash
cmake --build build --target fuhglgraphics_creature_screenshot
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_creature_screenshot \
    --prefix g30_creature --width 1280 --height 720 --frames 16
# creature_screenshot: mesh 16792 tris, maps 256x256
# creature_screenshot: mesh 17792 tris, maps 256x256
```

Wide shot — both creatures on the plain at dusk:

![G30 creatures: wide](../../images/g30_creature_wide.png)

Closeup of the quadruped flank — scale cells, stripes, and curvature-darkened folds between
limbs and torso:

![G30 creatures: closeup](../../images/g30_creature_closeup.png)

## G32 showcase — creatures on Corinthian columns, torch-lit

The G32 pipeline (`procedural/creaturegen.hpp`, design doc:
[docs/world/creatures.md](../../world/creatures.md)) extends G30: the allometric
`deriveBlueprint()` maps ecological inputs (body mass, locomotion, diet, climate) to coupled
proportions (bone radius ~ M^0.36, predator vs. prey eye position, climate fat/fur rules),
`buildBlueprintSkeleton()` adds bilateral symmetry + micro-asymmetry, `anatomySdf()` layers
bone/muscle/skin anchors (+ gravity sag), `extractSurface()` adds curvature and material
masks, `bakeMaterial()` bakes the Gray-Scott Turing pattern + countershading UV-free, and
`solveTwoBoneIk()` / `creatureGaitPose()` drive locomotion. Colors and patterns are derived
from the ecology by `derivePalette()` (biome background matching + Gloger's rule +
aposematism/nocturnal shifts, HSV harmony: belly/pattern/accent) and `derivePattern()`
(Gray-Scott feed/kill preset picked by the vegetation structure, Voronoi cells on rock,
countershading only in open terrain, Murray's-law rings on thin parts).
`examples/creature_showcase` renders three different G32 creatures (savanna herbivore with
stripes, nocturnal forest carnivore with spots, desert serpentine with countershading) side
by side on procedural Corinthian columns in a pitch-dark hall, lit only by flickering torch
point lights with G35 flame particles:

```bash
cmake --build build --target fuhglgraphics_creature_showcase
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_creature_showcase \
    --prefix g32_creature_showcase --width 1280 --height 720 --frames 16
```

Wide — horned herbivore, frontal-eyed carnivore and striped serpentine on their columns:

![G32 showcase: wide](../../images/g32_creature_showcase_wide.png)

Closeup of the carnivore in profile — Turing spots and countershading in torchlight:

![G32 showcase: closeup](../../images/g32_creature_showcase_closeup.png)

- CI: `docs-screenshots` renders `docs/images/ci/g32_creature_showcase_{wide,closeup}.png`,
  PSNR-gated against the checked-in references above.

## G32 fixes, humans, zombie mode and fantasy modes

The generator was reworked (details: [docs/world/creatures.md](../../world/creatures.md)
§10): realistic allometry, feet on the ground, hind legs for bipeds, visible eyes/ears,
scale-aware anatomy (`deriveAnatomy()`), a correct unwrap axis, readable Turing patterns,
sagittal knee IK. New: humans of any sex and age (`procedural/humangen.hpp`), a zombie
mode for creatures and humans and the human fantasy modes (robot, warrior, vampire).

```cpp
#include <fuhglgraphics/procedural/humangen.hpp>
using namespace fuhglgraphics::procedural;

HumanTraits t;
t.sex = Sex::Male;
t.ageYears = 72.f;                      // growth curve, proportions, ageing
const HumanBlueprint bp = deriveHumanBlueprint(t, /*seed=*/7u);
Skeleton skel = buildHumanSkeleton(bp);
Anatomy an = deriveHumanAnatomy(bp);
HumanLook look = deriveHumanLook(t, 7u);  // skin/hair/eyes + clothing by age

ZombieParams zp;                         // optional: zombie mode
zp.decay = 0.8f;
zombifySkeleton(skel, zp);               // works on creature skeletons too
an = zombifyAnatomy(an, skel, zp);
look = zombifyLook(look, zp);            // creatures: zombifyPalette(pal, zp)

SurfaceMasks surf = extractSurface(skel, an, 200);
paintHuman(surf, skel, bp, look, an);    // UV-free per-vertex colors
// walking: creatureGaitPose(skel, zombifyGait(deriveHumanGait(bp), zp), t, terrain)
```

```bash
cmake --build build --target fuhglgraphics_creature_lineup
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_creature_lineup \
    --prefix g32_lineup --width 1280 --height 720 --frames 16
```

Creatures from the fixed generator (polar herbivore, striped savanna herbivore, jungle biped,
spotted forest carnivore, desert serpent):

![G32 lineup: creatures](../../images/g32_lineup_creatures.png)

Humans by sex and age (84 ♂, 76 ♀, 38 ♂, 29 ♀, 15 ♀, 11 ♂, 6 ♀, 1 ♂):

![G32 lineup: humans](../../images/g32_lineup_humans.png)

Portraits (detail-region head meshes — carved sockets with lids, nose ridge/wings/nostrils,
lips, brows, lashes, stubble/beard, ageing lines, zombie face; `creature_lineup --only faces`):

![G32 lineup: faces](../../images/g32_lineup_faces.png)

Zombie mode on a herbivore, four humans and a carnivore:

![G32 lineup: zombies](../../images/g32_lineup_zombies.png)

### Fantasy modes: robot, warrior, vampire

`HumanModeParams` replaces the three modeling stages (skeleton -> musculature -> skin) plus the
gait, the same way `ZombieParams` does for creatures; `strength` 0 leaves the human unchanged.
Design details: [docs/world/creatures.md](../../world/creatures.md) 9.1.

```cpp
HumanModeParams mp;                       // Normal (default) | Robot | Warrior | Vampire
mp.mode = HumanMode::Robot;
mp.strength = 0.7f;
modeSkeleton(skel, mp);                   // upright rigid build, actuator housings, no hair
an = modeAnatomy(an, mp);                 // machined shell: hard blends, no fat, no folds
look = modeLook(look, mp);                // plating (panels, seams, joint gaps), no beard
const Gait gait = modeGait(deriveHumanGait(bp), mp);   // stiff, precise, barely breathing
// warrior: bone plates on shoulder/forearm/shin, dense musculature, bare scarred skin,
//          heavy stride - vampire: longer limbs/neck, high cheekbones, pointed ears, fangs,
//          alabaster skin with visible veins
```

The modes are exclusive with the zombie mode (both rewrite the same stages) and work with the
normal surface path: `paintHuman()` draws the plating/scars/veins, and the appended plate and
fang nodes are ordinary joints, so rigging and `exportRiggedGlb()` are unchanged.

Large open wounds (torn chest with ribs, neck bite, torn cheek with teeth, limb stripped to the
bone) and strand hair (`procedural/hairgen.hpp`, appended to the skinned mesh):

For anatomical humans, open wounds are aligned to the current skin surface. The cut removes skin, fat and muscle at different depths while preserving the original skeleton, including the ribs. Shading follows the actual tissue and irregular wound edges. Non-anatomical creatures retain the legacy exposed-bone fallback. The seed also selects the order, size and proportions of human wound regions; increasing decay widens and deepens the injuries without changing the order. The forearm probe follows the actual limb axis. Fine tears form a geometric irregular skin edge; fat remains as a narrow shelf, muscle bellies retract with advanced decay, and tendon attachments are retained exclusively from the existing muscle capsules and shaded along their fibre axes. Selected rim sections retain inward-curled skin flaps. Frayed muscle fibre bundles follow the axes of existing muscle capsules. Both details are part of the same SDF mesh and use the existing rig without extra joints. Zombie faces lose cheek volume asymmetrically, their lips retract, and the mouth opening is aligned with the existing dental row. Facial decay preserves the skull bones. Anatomical humans now have two dental arches with 16 individually shaped crowns each. The mandible, lower teeth and lower lips follow the new `jawHinge` rig joint; `poseHumanJaw()` opens the mouth up to 0.45 radians. Zombies open it according to decay. Dental topology remains stable across age morphs (not an exact primary dentition model). The iris has a smaller, clearer boundary relative to the eyeball. Use `creature_lineup --only dental` to render close-ups of open living and zombie mouths.

![G32 lineup: wounds](../../images/g32_lineup_wounds.png)

Walk-cycle poses (IK feet on the ground, arm swing; zombie shuffle with outstretched arms):

![G32 lineup: walk](../../images/g32_lineup_walk.png)

### Rig, skinning and glTF export

All figures are rigged (`procedural/creature_rig.hpp`): mesh once in the bind pose, then
animate by skinning — no re-meshing per frame.

```cpp
#include <fuhglgraphics/procedural/creature_rig.hpp>

const CreatureRig rig = buildRig(skel);                       // joints + inverse bind
const anim::SkinWeights sw = computeSkinWeights(surf.mesh, skel, 0.35f * an.skinBlendK);
const anim::AnimationClip walk = bakeGaitClip(skel, rig, gait); // one loopable cycle
// per frame (GPU, G14): palette from the clip
skinner.uploadPalette(rigPalette(rig, sampleClipPose(rig, walk, time)));
// export: skinned + animated glTF for Blender & co.
exportRiggedGlb("zombie.glb", surf.mesh, sw, rig, {walk});
```

`creature_lineup --glb <dir>` writes rigged .glb files of the skinned shot's figures. The
skinned shot below uses meshes generated once in the rest pose, deformed by the baked walk
clip on the GPU (same poses as the re-meshed walk shot above):

![G32 lineup: skinned](../../images/g32_lineup_skinned.png)

The MCP tool `procedural_creature` takes `preset: "g32" | "human"` (+ `massKg`, `locomotion`,
`diet` / `sex`, `age`, `skinTone`, `hairTone`, `hairStyle`, `hairLength`, `hairCurl`, `faceWidth` / `faceLength` / `faceJaw` / `faceChin` / `faceChinWidth` / `faceCheekbones`, `eyeSize` / `eyeSpacing` / `eyeOpening` / `browHeight`, `noseLength` / `noseWidth` / `noseBridge`, `lipFullness` / `mouthWidth` / `earSize` (all -1 .. 1), `faceVariation`, `bodyFat`, `muscle`, `heightScale`, `dimorphism`, `frame`, `fatDistribution`, `breastSize`), `zombie: true` (+ `decay`),
`mode: none|robot|warrior|vampire` (+ `modeStrength`, exclusive with `zombie`) and
`exportGlb: "<path>"` (rigged, skinned .glb with a baked walk clip).

## Tests

- `tests/test_procedural_creature.cpp` (unit): skeleton finalize (world positions accumulate,
  prim count, bounds), `creatureSdf` sign inside/outside + determinism + continuity along a
  limb line + noise modulation bounded by `detailAmp`, `meshCreature` (indexed mesh, unit
  gradient normals, uv in [0,1], curvature variation, determinism), curvature sign (two-sphere
  dumbbell: the smin neck is darker than the convex pole), `bakeCreatureMaps` (sizes, alpha,
  determinism, pattern variation), presets differ.
- `tests/gl_smoke_procedural.cpp` (gl_context): uploads a `meshCreature` quadruped and
  verifies it changes the center pixel.
- CI: `docs-screenshots` renders `docs/images/ci/g30_creature_{wide,closeup}.png`.
