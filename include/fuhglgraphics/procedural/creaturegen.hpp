#pragma once

/// @file creaturegen.hpp
/// @brief G32: full procedural-creature pipeline (design: docs/world/creatures.md).
/// Language- and engine-agnostic algorithms implemented on top of G24 noise, G25 marching
/// cubes, G29 SDF smooth-min and the G30 Skeleton. Pure CPU, deterministic per seed.
///
/// 1. Allometry: `deriveBlueprint(Ecology)` maps ecological inputs (body mass, locomotion,
///    diet, climate) through allometric power laws (bone radius ~ M^0.36, body length ~
///    M^0.27, ...) plus categorical rules (predator -> frontal eyes, prey -> lateral eyes;
///    cold climate -> fat/fur/compact body, Bergmann/Allen) to a coupled `Blueprint`.
///    `buildBlueprintSkeleton()` instantiates it as a bilateral-symmetry skeleton graph
///    (left side mirrored from the right, plus small seeded micro-asymmetry).
/// 2. Layered anatomy SDF: `anatomySdf()` combines bone anchors (small blend radius, hard),
///    muscle strands (tapered capsules with a fusiform radius profile, medium radius) and a
///    skin/fat overlay (large radius + gravity sag) via smooth-min, then modulates simplex
///    fBm (folds) and Worley cells (scales) directly into the field.
/// 3. `extractSurface()` meshes the field via G25 marching cubes and adds per-vertex analytic
///    gradient normals, Laplacian curvature and a material mask (skin/keratin/eye) from the
///    nearest primitive's BodyPart.
/// 4. `biomeInfo()` + `derivePalette()` map ecology -> colors via biological camouflage rules
///    (background matching to the biome's dominant colors, Gloger's rule: warm+humid ->
///    darker/saturated, aposematic warning colors for small toxic animals, cool dark shift for
///    nocturnal ones) in HSV with fixed harmony rules (belly = half saturation at V=0.8,
///    pattern = analogous hue +15 deg darker, accent = complementary +180 deg);
///    `derivePattern()` picks the Gray-Scott feed/kill preset from the environment (spots in
///    dense vegetation, stripes in tall grass, Voronoi disruptive cells on rock, countershading
///    only in open terrain) and scales feature size with body mass; `reactionDiffusion()` runs
///    the Gray-Scott Turing pattern on the seamless cylindrical domain (u wraps, Murray's-law
///    coupling: thin parts sample faster along v -> rings); `bakeMaterial()` bakes UV-free
///    object-space albedo + normal maps with countershading, curvature darkening, pattern and
///    material transitions (keratin, accent eyes).
/// 5. `solveTwoBoneIk()` (analytic, law of cosines) + `creatureGaitPose()` produce per-frame
///    poses: footholds on a terrain heightfield, gait phase offsets per leg, a traveling
///    wave along spine/tail and a breathing cycle.
/// 6. Humans (`humangen.hpp`): sex- and age-dependent anthropometry on the same skeleton/SDF
///    pipeline. 7. Zombie mode (`zombify*()` below): decay applied to creatures and humans.

#include <fuhglgraphics/procedural/creature.hpp>
#include <fuhglgraphics/procedural/noise.hpp>

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <cstdint>
#include <functional>
#include <vector>

namespace fuhglgraphics::procedural {

// --- 1. evolutionary blueprint & allometry -----------------------------------------

/// @brief Locomotion class of the creature (drives leg count / torso orientation / tail).
enum class Locomotion { Quadruped, Biped, Serpentine };
/// @brief Diet drives eye position (predator vs. prey) and horn rules.
enum class Diet { Herbivore, Carnivore, Omnivore };
/// @brief Climate zone drives fat thickness, fur density, ear size (Bergmann/Allen rules).
enum class Climate { Polar, Temperate, Tropical, Arid };

/// @brief Spawn biome — drives the color/pattern mappers (background matching, Gloger's
/// rule, environment-to-pattern rules).
enum class CreatureBiome { Desert, Savanna, TemperateForest, Jungle, Tundra, Mountains, Swamp,
                   CoastalOcean };

/// @brief Derived properties of a biome: dominant ground/vegetation color (for background
/// matching), humidity + temperature (Gloger's rule, roughness), vegetation density and
/// structure (spots vs. stripes vs. none), rocky flag (Voronoi disruptive coloration).
struct BiomeInfo {
    CreatureBiome biome;
    fuhgl::math::Vec3 baseColor{0.5f, 0.5f, 0.5f}; ///< dominant color (background matching)
    float humidity = 0.5f;    ///< 0..1 (Gloger: warm+humid -> darker/saturated; also roughness)
    float temperature = 0.5f; ///< 0..1 (Gloger)
    float vegetation = 0.5f;  ///< density 0..1 (pattern choice)
    bool verticalStalks = false; ///< tall grass/reeds -> vertical stripes
    bool rocky = false;          ///< sharp rock edges -> Voronoi cell pattern
};

/// @brief Biome property table (deterministic, hand-tuned per biome).
BiomeInfo biomeInfo(CreatureBiome b);

/// @brief Ecological input vector: the only free inputs of the generator.
struct Ecology {
    float bodyMassKg = 20.f;                     ///< body mass M
    Locomotion locomotion = Locomotion::Quadruped;
    Diet diet = Diet::Omnivore;                  ///< predator vs. prey
    Climate climate = Climate::Temperate;
    CreatureBiome biome = CreatureBiome::TemperateForest;        ///< spawn biome (colors + pattern rules)
    bool nocturnal = false;                      ///< day or night activity
    bool toxic = false;                          ///< poisonous/defended -> aposematism
};

/// @brief Coupled proportion vector (allometric output). All lengths in world units.
struct Blueprint {
    float bodyLength = 1.f;      ///< torso length along +Z
    float bodyRadius = 0.30f;    ///< torso radius
    float legLength = 0.60f;     ///< hip/shoulder to ground at rest
    float boneRadius = 0.05f;    ///< allometric: ~ mass^0.36
    float neckLength = 0.40f;
    float headSize = 0.20f;
    float tailLength = 0.80f;
    float eyeSize = 0.05f;
    float eyeForward = 0.3f;     ///< 0 = lateral (prey), 1 = frontal (predator)
    float earSize = 0.10f;       ///< Allen's rule: small in cold climates
    float fatThickness = 0.02f;  ///< subcutaneous fat (climate insulation)
    float furDensity = 0.5f;     ///< 0..1 bump-only fur
    bool horns = false;
    float hornLength = 0.20f;
    int legPairs = 2;            ///< 2 quadruped, 1 biped (hind legs), 0 serpentine
    bool upright = false;        ///< biped: vertical torso ellipsoid
    float bodyMassKg = 20.f;     ///< input mass (kept for the gait/anatomy scaling laws)
    unsigned seed = 1u;
};

/// @brief Rule-based parameter generator: ecological inputs -> coupled proportions.
/// Power laws for size-driven parameters, decision table for categorical ones
/// (diet -> eyeForward, climate -> fat/fur/ears/compactness, locomotion -> legs/tail).
Blueprint deriveBlueprint(const Ecology& eco, unsigned seed);

/// @brief Instantiates a blueprint as a G30 skeleton graph with bilateral symmetry
/// (right side mirrored to the left, x -> -x) plus small seeded micro-asymmetry.
/// Node naming: "torso", "neck", "head", "jaw", "eyeL"/"eyeR", "earL"/"earR",
/// "hornL"/"hornR" (if any), "shoulderL/R"+"elbowL/R"+"footFL/R" (quadrupeds only),
/// "hipL/R"+"kneeL/R"+"footHL/HR" (quadrupeds and bipeds), "tail1..n". The torso height is
/// chosen so the feet stand exactly on y = 0 (serpentine: belly on the ground); eyes, ears
/// and horns sit on the head ellipsoid's surface (visible, not buried). Finalized.
Skeleton buildBlueprintSkeleton(const Blueprint& bp);

// --- 2. anatomically layered SDF ----------------------------------------------------

/// @brief Parameters of the three anatomical SDF layers + surface detail.
/// @brief Which anatomical layers `anatomySdf()` returns (bodies built from TissueLayer nodes):
/// the finished skin, the muscles over the skeleton (ecorche), or the bare skeleton.
enum class AnatomyView : std::uint8_t { Skin = 0, Muscles = 1, Skeleton = 2 };

struct Anatomy {
    unsigned seed = 1u;
    AnatomyView view = AnatomyView::Skin;
    /// @brief skin blend radius over the muscle layer (tissue bodies): small = defined
    /// muscles under the skin, large = smooth / soft
    float tissueSkinK = 0.f;
    float boneBlendK = 0.02f;     ///< small blend radius -> hard bone anchors / sharp keratin
    float muscleBlendK = 0.08f;   ///< medium radius -> muscle strands
    float skinBlendK = 0.25f;     ///< large radius -> soft skin/fat overlay
    float boneRadiusScale = 0.55f;///< bone anchors smaller than the muscle radius
    float sagAmp = 0.04f;         ///< gravity sag amplitude of the skin layer
    float sagHeight = 0.6f;       ///< sag decay height above ground
    float detailAmp = 0.02f;      ///< simplex fBm amplitude (folds/wrinkles) in the field
    float detailFreq = 6.f;
    int detailOctaves = 2;
    float scaleAmp = 0.012f;      ///< worley scale amplitude (cones per cell)
    float scaleFreq = 9.f;        ///< worley cell frequency
    float fatThickness = 0.f;     ///< subcutaneous fat added to the skin layer (world units)
    float woundDepth = 0.f;       ///< zombie mode: depth of rotten flesh wounds (0 = none)
    float woundFreq = 3.f;        ///< zombie mode: wound cell frequency (object space)
    float woundCoverage = 0.3f;   ///< zombie mode: fraction of the surface with wounds 0..1
};

/// @brief Blueprint -> anatomy: blend radii, sag and detail scale with the body radius as
/// documented (k_bone ~ 0.02 R, k_muscle ~ 0.08 R, k_skin ~ 0.25 R; fat from the blueprint),
/// so tiny and huge animals keep the same shape instead of melting into a blob.
Anatomy deriveAnatomy(const Blueprint& bp);

/// @brief Layered creature SDF (negative inside): smin of bone layer (k_bone), muscle layer
/// (fusiform-profile capsules, k_muscle) and skin layer (full radius + fat + gravity sag,
/// k_skin), plus simplex fBm detail and worley scale cones modulated into the field.
float anatomySdf(const Skeleton& skel, const Anatomy& an, const fuhgl::math::Vec3& p);

/// @brief Reusable evaluator of `anatomySdf()` with the noise tables built once (hot loops:
/// surface projection of morph targets, regressors, baking). Keeps a pointer to `skel`,
/// which must outlive the field. Thread-safe for concurrent const evaluation.
class AnatomyField {
public:
    AnatomyField(const Skeleton& skel, const Anatomy& an);
    float operator()(const fuhgl::math::Vec3& p) const;
    /// @brief Gradient by a 4-tap tetrahedral finite difference with step `h`.
    fuhgl::math::Vec3 gradient(const fuhgl::math::Vec3& p, float h) const;
    const Skeleton& skeleton() const { return *skel_; }
    const Anatomy& anatomy() const { return an_; }

private:
    const Skeleton* skel_;
    Anatomy an_;
    Noise noise_;
};

// --- 3. surface extraction & masks --------------------------------------------------

/// @brief Material classification per surface point.
enum class SurfaceMaterial : std::uint8_t { Skin = 0, Keratin = 1, Eye = 2, Hair = 3 };

/// @brief Meshed creature surface with analytic per-vertex data.
struct SurfaceMasks {
    fuhgl::render::MeshData mesh;          ///< 11 floats/vertex: pos, normal, color, uv
    std::vector<float> curvature;          ///< per-vertex ~mean curvature (Laplacian-based)
    std::vector<std::uint8_t> material;    ///< per-vertex SurfaceMaterial from nearest prim
    fuhgl::math::Vec3 bmin{0.f, 0.f, 0.f}, bmax{0.f, 0.f, 0.f};
};

/// @brief Meshes `anatomySdf` over the skeleton bounds + margin via G25 marching cubes, then
/// fills per-vertex gradient normals, Laplacian curvature (negative = concave crease) and the
/// material mask (Horn/Foot/Jaw prims -> Keratin, sharp via the small bone blend radius).
SurfaceMasks extractSurface(const Skeleton& skel, const Anatomy& an, int resolution,
                            const fuhgl::math::Vec3& baseColor = {1.f, 1.f, 1.f});

/// @brief Like `extractSurface()` but meshes only the box [regionMin, regionMax] (clipped to
/// the body bounds) — a detail region such as the head at a much finer voxel size for
/// portraits. The mesh is open where the body crosses the region boundary; uvs/masks use
/// the full body's frame, so it matches `bakeMaterial()` / `paintSurface()` / `paintHuman()`.
SurfaceMasks extractSurfaceRegion(const Skeleton& skel, const Anatomy& an, int resolution,
                                  const fuhgl::math::Vec3& regionMin,
                                  const fuhgl::math::Vec3& regionMax,
                                  const fuhgl::math::Vec3& baseColor = {1.f, 1.f, 1.f});

// --- 4. UV-free texturing & materiality ---------------------------------------------

/// @brief Color palette + roughness of the creature.
struct Palette {
    fuhgl::math::Vec3 dorsal{0.35f, 0.32f, 0.25f};  ///< back color (countershading dark)
    fuhgl::math::Vec3 ventral{0.75f, 0.70f, 0.58f}; ///< belly color (light)
    fuhgl::math::Vec3 accent{0.50f, 0.20f, 0.12f};  ///< accent regions (eyes/combs, <=5-10% via material mask)
    fuhgl::math::Vec3 patternColor{0.50f, 0.20f, 0.12f}; ///< Turing/Voronoi pattern (spots/stripes)
    fuhgl::math::Vec3 keratin{0.85f, 0.82f, 0.72f}; ///< horns/claws/hooves
    float roughness = 0.55f;
    float furDensity = 0.5f;     ///< 0..1: bump-only fur in the baked height field
    // zombie mode overlays (0 = healthy animal)
    float rot = 0.f;             ///< 0..1 coverage of rot/necrosis blotches
    fuhgl::math::Vec3 rotColor{0.24f, 0.25f, 0.13f};   ///< necrotic patches
    float blood = 0.f;           ///< 0..1 dried blood around mouth/feet + splatter
    fuhgl::math::Vec3 bloodColor{0.33f, 0.04f, 0.03f};
    fuhgl::math::Vec3 woundColor{0.34f, 0.08f, 0.07f}; ///< exposed flesh inside wounds
};

/// @brief Ecology -> palette via biological camouflage rules, computed in HSV with fixed
/// harmony rules: background matching (base = biome dominant color), Gloger's rule
/// (warm+humid -> darker + more saturated pigments, dry/cold -> lighter/paler), aposematism
/// (small toxic -> max saturation + hard contrast warning colors; large herbivores -> muted
/// desaturated earth tones), nocturnal (cool blue/violet shift, much lower value), then
/// belly = same hue +5 deg, half saturation, V=0.8; pattern = hue +15 deg, darker V=0.15;
/// accent = complementary hue +180 deg, high saturation (applied only to masked regions);
/// roughness from biome humidity (wet -> glossy, dry -> matte).
Palette derivePalette(const Ecology& eco);

/// @brief Which pattern generator `bakeMaterial()` uses.
enum class PatternMode {
    ReactionDiffusion,  ///< Gray-Scott Turing pattern (spots/stripes/labyrinth/networks)
    VoronoiCells,       ///< Worley cell borders with hard contrast (disruptive, rocky terrain)
    CountershadingOnly  ///< no hard pattern — soft countershading + fine grain (open terrain)
};

/// @brief Pattern parameters on the cylindrical domain
/// (u = angle around the body axis, periodic/seamless; v = along +Z, clamped).
struct Pattern {
    unsigned seed = 1u;
    int gridU = 96;               ///< pattern grid resolution (u = around the body)
    int gridV = 192;              ///< (v = along the body)
    float feed = 0.055f;          ///< Gray-Scott F
    float kill = 0.062f;          ///< Gray-Scott k
    float diffU = 0.16f;          ///< D_U (Laplacian coefficient, in cells/step)
    float diffV = 0.08f;          ///< D_V
    int iterations = 600;
    float anisotropy = 1.f;       ///< >1 stretches cells along the body axis -> stripes
    float threshold = 0.5f;       ///< pattern mask threshold on V normalized by its max
    float softness = 0.08f;       ///< smoothstep width around the threshold
    bool countershading = true;   ///< dark back / light belly from the up/down position
    float curvatureDarkening = 4.f; ///< darken concave creases by the curvature mask
    float bumpStrength = 1.5f;    ///< normal-map strength of the baked height field
    PatternMode mode = PatternMode::ReactionDiffusion;
    float strength = 1.f;         ///< 0 = no hard pattern (open terrain: countershading only)
    float frequencyScale = 1.f;   ///< <1 = larger, rarer features (bigger animals)
    bool murrayCoupling = true;   ///< thin parts (tail) -> rings via faster sampling along v
    float voronoiFreq = 7.f;      ///< VoronoiCells: cell frequency in object space
    float voronoiContrast = 0.06f;///< VoronoiCells: hard cell-border contrast
};

/// @brief Ecology -> pattern parameters: environment-to-pattern rules (dense vegetation ->
/// Gray-Scott leopard spots f=0.030/k=0.062, tall grass -> zebra stripes f=0.029/k=0.057
/// with vertical anisotropy 2.5, on a 40x80 grid (one feature ~ a readable spot/stripe), mixed cover -> labyrinth f=0.055/k=0.062, swamp -> giraffe
/// networks f=0.014/k=0.054, rocky mountains -> Voronoi disruptive cells, open terrain ->
/// countershading only). Feature size scales with body mass (bigger animal -> larger,
/// rarer features via `frequencyScale`). `murrayCoupling` on: thin body parts (tail) sample
/// the pattern faster along the body axis -> rings (Murray's law).
Pattern derivePattern(const Ecology& eco, unsigned seed);

/// @brief Runs the Gray-Scott reaction-diffusion on the cylindrical grid. Returns the
/// pattern mask `m(u,v)` in [0,1] (size gridU*gridV, index i + gridU*j), deterministic per
/// seed; `anisotropy > 1` yields stripes along the body axis, ~1 yields spots.
std::vector<float> reactionDiffusion(const Pattern& pt);

/// @brief Baked UV-free material maps (RGBA8, size x size, cylindrical unwrap: u wraps,
/// v along the body axis). The unwrap cylinder runs through the torso center (node 0)
/// along +Z, or along +Y for upright bodies (torso ellipsoid taller than long) — the same
/// mapping `extractSurface()` writes into the vertex uvs. The surface point of each texel is found by bisecting a ray
/// from the body axis on the SDF, so all noise is evaluated at the true 3D object-space
/// point (seamless). Albedo = countershading * Turing pattern * curvature darkening *
/// keratin override; the normal map comes from an fBm + worley-groove height field.
struct BakedMaps {
    int size = 0;
    std::vector<unsigned char> albedo;    ///< RGBA8
    std::vector<unsigned char> normal;    ///< tangent-space RGBA8
    std::vector<unsigned char> material;  ///< per-texel SurfaceMaterial
    fuhgl::math::Vec3 bmin{0.f, 0.f, 0.f}, bmax{0.f, 0.f, 0.f};
};

BakedMaps bakeMaterial(const Skeleton& skel, const Anatomy& an, const Palette& pal,
                       const Pattern& pt, int size);

/// @brief Truly UV-free alternative to `bakeMaterial()`: evaluates the same albedo (palette,
/// pattern, countershading, masks, zombie overlays) at every mesh vertex and writes it into
/// the vertex color (times the curvature shade). No texture needed (albedoTexture = null).
void paintSurface(SurfaceMasks& surf, const Skeleton& skel, const Anatomy& an,
                  const Palette& pal, const Pattern& pt);

// --- 5. procedural locomotion & kinematics ------------------------------------------

/// @brief Terrain heightfield query: y = terrain(x, z). Used for footholds and root height.
using TerrainFn = std::function<float(float x, float z)>;

/// @brief Gait + secondary-motion parameters.
struct Gait {
    float cycleHz = 0.8f;         ///< gait cycle frequency (scales ~ M^-0.18)
    float strideLength = 0.5f;    ///< foothold travel per cycle (world units)
    float liftHeight = 0.08f;     ///< swing apex height
    float spineWaveAmp = 0.03f;   ///< traveling-wave amplitude at the tail tip
    float spineWaveLength = 0.8f; ///< wave length along the spine (world units)
    float breathAmp = 0.02f;      ///< thorax breathing displacement (fraction of radius)
    float breathHz = 0.25f;       ///< breaths per second (~ M^-0.17, Kleiber)
    fuhgl::math::Vec3 moveDir{0.f, 0.f, 1.f}; ///< travel direction (xz-plane, normalized inside)
    std::vector<float> legPhases; ///< per-leg phase offsets in [0,1); default: lateral walk
    float armSwing = 0.35f;       ///< free limbs (ArmUpper chains): swing amplitude [rad]
    float limp = 0.f;             ///< 0..1: affected legs take shorter, lower, late steps
    bool limpLeft = false;        ///< false = right side (legacy default), true = left side
};

/// @brief Mass -> gait (docs 5.3/5.4): cycleHz ~ M^-0.18, stride ~ M^0.3 (bounded by the leg
/// length), breathHz ~ M^-0.17 (Kleiber); serpentine bodies get a strong lateral wave.
Gait deriveGait(const Blueprint& bp);

/// @brief Analytic two-bone IK (law of cosines): computes the mid joint (knee/elbow) for a
/// chain root -> mid -> end with segment lengths `l1`, `l2` reaching `target`. The bend axis
/// `bendAxis` (e.g. the outward body normal for legs) fixes the plane of the solution.
/// Unreachable targets are clamped to |l1 +- l2|. Returns false when degenerate.
bool solveTwoBoneIk(const fuhgl::math::Vec3& root, const fuhgl::math::Vec3& target,
                    float l1, float l2, const fuhgl::math::Vec3& bendAxis,
                    fuhgl::math::Vec3& midOut);

/// @brief One posed frame: world-space joint positions, one per skeleton node (same order as
/// `skel.nodes`). The body follows the terrain under the root; leg chains
/// (LegUpper->LegLower->Foot) are IK-solved onto footholds on the terrain (phase per leg,
/// swing lift, stride along `moveDir`, the rest-pose foot clearance is kept so soles stay on
/// the ground). The knee/elbow bends in the plane of its rest pose (sagittal for mammals and
/// humans, sprawled for reptiles); if a foothold is out of reach the whole body is lowered
/// instead of tearing the foot off the shin. Children of moved joints (toes, hands) follow
/// rigidly. Free limbs (ArmUpper chains) swing opposite to the same-side leg. The spine/tail
/// chain gets a traveling lateral wave with an envelope growing toward the tail; nodes
/// attached to the thorax get the radial breathing displacement. `terrain` may be empty ->
/// flat ground y=0.
std::vector<fuhgl::math::Vec3> creatureGaitPose(const Skeleton& skel, const Gait& gait,
                                                float time, const TerrainFn& terrain);

/// @brief Posed copy of a skeleton: the node offsets are re-derived from world-space joint
/// positions (e.g. from `creatureGaitPose()`, same order as `skel.nodes`) and finalized, so
/// re-meshing it makes the geometry follow the pose (docs 5.5 step 5).
Skeleton applyPose(const Skeleton& skel, const std::vector<fuhgl::math::Vec3>& pose);

// --- 7. zombie mode (creatures and humans) ------------------------------------------

/// @brief Zombie-mode parameters; the same params work on G32 creatures and on humans.
struct ZombieParams {
    float decay = 0.7f;          ///< 0 = fresh .. 1 = heavily decomposed
    unsigned seed = 1u;          ///< which parts are missing/broken, wound placement
    float armRaise = 1.f;        ///< humans: 0 = arms hanging .. 1 = classic outstretched arms
    bool missingParts = true;    ///< allow lost ears/hand/tail tip/horn (seeded, decay-scaled)
    /// @brief number of large open wounds (torn chest with ribs, neck bite, torn cheek with
    /// teeth, limb stripped to the bone, thigh chunk); -1 = from decay (round(4 * decay)).
    /// Anatomical humans select regions in a seed-dependent order; a larger budget
    /// extends that sequence, and decay controls wound size and penetration.
    int bigWounds = -1;
};

/// @brief Zombie posture/anatomy on any skeleton (re-finalized): slouched spine + drooping,
/// tilted head, gaping jaw, emaciated limbs, a limp foot turned inward, outstretched
/// (asymmetric) arms on humans, and — seeded, more likely with decay — a missing ear, hand,
/// tail tip or broken horn.
void zombifySkeleton(Skeleton& skel, const ZombieParams& zp);

/// @brief Zombie flesh: carves rotten wounds into the skin/muscle layers (bone stays, so deep
/// wounds expose it), more wrinkles/folds. Sizes scale with the torso radius of `skel`.
Anatomy zombifyAnatomy(const Anatomy& an, const Skeleton& skel, const ZombieParams& zp);

/// @brief Zombie colors in HSV: desaturated sickly grey-green skin, dark necrotic pattern,
/// milky eyes, yellowed keratin, rot blotches + dried blood (`Palette::rot/blood`).
Palette zombifyPalette(const Palette& pal, const ZombieParams& zp);

/// @brief Zombie locomotion: slow shuffling (low lift, short stride), limp, more sway, stiff
/// arms, no breathing.
Gait zombifyGait(const Gait& g, const ZombieParams& zp);

} // namespace fuhglgraphics::procedural
