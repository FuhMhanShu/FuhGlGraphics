#pragma once

/// @file humangen.hpp
/// @brief G32 extension: procedural humans of any sex and age on the creature pipeline
/// (design: docs/world/creatures.md, section 8). Same building blocks as the animals —
/// skeleton graph -> layered anatomy SDF -> marching cubes -> UV-free coloring -> IK gait —
/// driven by anthropometric growth curves instead of allometry:
///
/// - stature by age and sex (growth curve, earlier female puberty growth spurt, adult
///   plateau, ~4-5 cm age-related shrinking after 40);
/// - body proportions that change with age: the head is 1/4 of the body length at birth and
///   ~1/7.5 for adults, legs grow from ~1/3 to ~1/2 of the stature, babies are chubby;
/// - sexual dimorphism that fades in with puberty: broader shoulders, thicker neck, brow
///   ridge and stronger jaw for males; wider hips, narrower waist and breasts for females;
/// - ageing: forward stoop (kyphosis), muscle loss (thinner limbs), wrinkles in the field,
///   grey/receding hair, paler skin;
/// - clothing as UV-free per-vertex paint by body region (baby onesie, kids' t-shirt +
///   shorts, adult shirt/blouse + trousers, cardigan for the elderly).
///
/// Zombie mode works on humans as well: `zombifySkeleton()` / `zombifyAnatomy()` /
/// `zombifyGait()` from creaturegen.hpp plus `zombifyLook()` here.

#include <fuhglgraphics/procedural/creaturegen.hpp>

namespace fuhglgraphics::procedural {

/// @brief Biological sex (drives the post-pubertal dimorphism).
enum class Sex { Female, Male };

/// @brief Hair style; Auto picks one from sex, age and seed.
enum class HairStyle { Auto, Bald, Short, Long };

/// @brief Face shape sliders, each -1 .. +1 (0 = no change; +-1 is a clearly visible extreme,
/// about +-15-25 %). They are added to the seeded individual variation (`HumanTraits::faceVariation`),
/// so set `faceVariation = 0` for the exact shape of the sliders.
struct HumanFace {
    float width = 0.f;       ///< narrow .. wide face (cheek to cheek)
    float length = 0.f;      ///< short .. long lower face (chin and mouth lower)
    float jaw = 0.f;         ///< soft, narrow jaw .. strong, wide jaw (angle width)
    float chin = 0.f;        ///< receding .. prominent chin
    float chinWidth = 0.f;   ///< pointed .. square chin
    float cheekbones = 0.f;  ///< flat .. high, wide cheekbones
    float eyeSize = 0.f;     ///< small .. large eyes
    float eyeSpacing = 0.f;  ///< close-set .. wide-set eyes
    float eyeOpening = 0.f;  ///< narrow slits .. wide open
    float browHeight = 0.f;  ///< low .. high brows
    float noseLength = 0.f;  ///< small .. large, projecting nose
    float noseWidth = 0.f;   ///< narrow .. wide nostril wings
    float noseBridge = 0.f;  ///< flat/concave .. high, prominent bridge
    float lipFullness = 0.f; ///< thin .. full lips
    float mouthWidth = 0.f;  ///< small .. wide mouth
    float earSize = 0.f;     ///< small .. large ears
};

/// @brief Free inputs of the human generator.
struct HumanTraits {
    Sex sex = Sex::Female;
    float ageYears = 30.f;     ///< 0 (newborn) .. 100
    float heightScale = 1.f;   ///< individual stature multiplier (1 = population median)
    float bodyFat = 0.35f;     ///< 0 lean .. 1 obese
    float muscle = 0.5f;       ///< 0 .. 1
    /// @brief Strength of the sex-specific features (shoulder/hip/waist widths, limb and neck
    /// thickness, hands and feet, jaw, brow ridge, nose, breasts, fat pads). 0 = androgynous,
    /// 1 = the measurement sheets, up to 1.5 = pronounced (default 1.25: women and men are
    /// told apart at a glance, also at game distance). Fades in with puberty.
    float dimorphism = 1.25f;
    /// @brief Skeletal frame size: 0 slight (narrow shoulders, hips, wrists, ankles) .. 0.5
    /// average .. 1 broad. Independent of stature, fat and muscle.
    float frame = 0.5f;
    /// @brief Where body fat sits (it grows with `bodyFat`): -1 central / "apple" (belly,
    /// chest, waist, neck), 0 typical for the sex, 1 peripheral / "pear" (hips, buttocks,
    /// thighs, arms).
    float fatDistribution = 0.f;
    /// @brief Breast volume: < 0 automatic (sex, puberty, body fat), 0 .. 1 override for any
    /// sex (scaled by puberty).
    float breastSize = -1.f;
    float skinTone = 0.35f;    ///< 0 very light .. 1 very dark
    float hairTone = 0.5f;     ///< 0 blond .. 0.5 brown .. 1 black (grey added with age)
    float eyeTone = 0.6f;      ///< 0 blue .. 0.5 green/hazel .. 1 dark brown
    HairStyle hair = HairStyle::Auto;
    /// @brief Hair length [m]; < 0 automatic (style, sex, age). Short: 0.01 .. 0.14, Long: 0.08 .. 0.7
    /// (long style with ~0.12 m is a bob).
    float hairLength = -1.f;
    /// @brief Hair curl: < 0 automatic (seeded), 0 straight .. 0.35 waves .. 1 tight ringlets.
    float hairCurl = -1.f;
    /// @brief Face shape sliders (see `HumanFace`), added to the seeded variation.
    HumanFace face;
    /// @brief Strength of the seeded individual face variation: 0 = every seed gets the same
    /// average face (plus the sliders), 1.5 (default) = clearly different individuals, up to 3.
    float faceVariation = 1.5f;
};

/// @brief Coupled anthropometric proportions (meters) derived from the traits.
struct HumanBlueprint {
    Sex sex = Sex::Female;
    float age = 30.f;
    float stature = 1.65f;        ///< standing height
    float headHeight = 0.22f;     ///< vertex to chin
    float neckLength = 0.10f;
    float trunkLength = 0.52f;    ///< hip joint to shoulder line
    float legLength = 0.82f;      ///< hip joint height above the floor
    float shoulderWidth = 0.36f;  ///< joint to joint
    float chestWidth = 0.33f, chestDepth = 0.21f;
    float waistWidth = 0.26f, waistDepth = 0.18f;
    float hipWidth = 0.36f, hipDepth = 0.21f;
    float upperArm = 0.30f, forearm = 0.24f, hand = 0.18f;
    float thigh = 0.40f, shin = 0.38f, ankleHeight = 0.065f, footLength = 0.24f;
    float upperArmR = 0.045f, forearmR = 0.035f, wristR = 0.025f;
    float thighR = 0.08f, kneeR = 0.05f, ankleR = 0.035f, neckR = 0.05f;
    float puberty = 1.f;          ///< 0 child .. 1 adult (dimorphism weight)
    float dimorphism = 1.25f;     ///< `HumanTraits::dimorphism` (0 .. 1.5): scales the sex-specific features
    float frame = 0.5f;           ///< `HumanTraits::frame`
    float fatDistribution = 0.f;  ///< `HumanTraits::fatDistribution`
    float elderly = 0.f;          ///< 0 .. 1 ageing weight (stoop, wrinkles, grey)
    float babyFat = 0.f;          ///< 0 .. 1 infant roundness
    float breast = 0.f;           ///< 0 .. 1 breast volume (adult females)
    float bellyFat = 0.f;         ///< 0 .. 1 abdominal fat
    float browRidge = 0.f;        ///< 0 .. 1
    float jaw = 0.5f;             ///< 0 .. 1 jaw/chin prominence
    HumanFace face;               ///< effective face shape: sliders + seeded variation (clamped to +-1.5, weaker in children)
    float kyphosis = 0.f;         ///< 0 .. 1 forward stoop
    HairStyle hair = HairStyle::Short;
    float hairVolume = 1.f;       ///< hair thickness (0.3 baby fuzz .. 1)
    float hairLength = -1.f;      ///< strand length [m], < 0 automatic (see HumanTraits::hairLength)
    float hairCurl = -1.f;        ///< < 0 automatic (see HumanTraits::hairCurl)
    float facialHair = 0.f;       ///< 0 clean-shaven, ~0.4 stubble, 1 full beard (adult males, seeded)
    /// @brief true: the hair volume comes from strand geometry (`generateHair`), the
    /// skeleton only keeps a thin scalp layer instead of the sculpted hair cap / long-hair blobs
    bool strandHair = false;
    /// @brief true: the body below the head is modelled from the skeleton outward (bones ->
    /// muscles -> skin, `addHumanAnatomy`); false: the classic blob torso and limbs
    bool anatomical = true;
    float muscle = 0.5f;          ///< 0 .. 1 muscle mass (traits)
    float fat = 0.35f;            ///< 0 .. 1 body fat (traits)
    unsigned seed = 1u;
};

/// @brief Traits -> proportions via growth curves and dimorphism/ageing rules (see file
/// comment). Deterministic per seed (individual body proportions and facial features).
HumanBlueprint deriveHumanBlueprint(const HumanTraits& t, unsigned seed);

/// @brief Builds the human skeleton graph (upright torso, facing +Z, feet on y = 0).
/// Nodes: "torso" (chest, root), "waist", "pelvis", "gluteL/R", "breastL/R" (if any),
/// "neck", "head", "chin", "nose", "browRidge", "eyeL/R", "earL/R", "hair" (+ "hairBack",
/// "hairTip" for long hair), "shoulderL/R" -> "elbowL/R" -> "wristL/R" -> "handL/R"
/// (ArmUpper/ArmLower/Hand), "hipL/R" -> "kneeL/R" -> "ankleL/R" -> "toeL/R", "heelL/R"
/// (LegUpper/LegLower/Foot, compatible with `creatureGaitPose`). Finalized. The bind pose
/// is the rigging A-pose: arms `kHumanArmPoseRad` from vertical.
Skeleton buildHumanSkeleton(const HumanBlueprint& bp);

/// @brief Copy and pose the anatomical lower jaw about its condyle hinge.
/// Opening angle in radians, clamped to [0, 0.45]; upper jaw remains fixed.
/// The returned skeleton is finalized; non-anatomical skeletons are unchanged.
Skeleton poseHumanJaw(const Skeleton& rest, float angleRadians);

/// @brief Bind-pose angle of the human arms from vertical (40 deg, measurement sheet).
constexpr float kHumanArmPoseRad = 0.698f;
/// @brief Arm angle from vertical of the human clip posture (relaxed arms for idle/walk).
constexpr float kHumanArmRestRad = 0.14f;

/// @brief The clip posture of a human: `rest` with the arm subtrees lowered from the bind
/// A-pose to `kHumanArmRestRad` (finalized).
Skeleton humanArmRestPosture(const Skeleton& rest);

/// @brief Builds the body from the skeleton outward on a finalized human skeleton (called by
/// `buildHumanSkeleton` when `bp.anatomical`): real bones (vertebral column, rib cage with
/// sternum, clavicles, scapulae, pelvis, femur/patella/tibia/fibula, humerus/radius/ulna,
/// hand and foot bones, skull with mandible) as `TissueLayer::Skeletal` nodes, the major
/// muscles from origin to insertion on those bones (trapezius, deltoid, pectoralis,
/// latissimus, serratus, abdominals, obliques, erector spinae, glutes, quadriceps, adductors,
/// sartorius, hamstrings, calf, tibialis, biceps, brachialis, triceps, forearm groups,
/// sternocleidomastoid, neck, masseter, temporalis) as `TissueLayer::Muscle` capsules whose
/// ends follow their own joints, and fat pads (breasts, hips, belly) as `TissueLayer::Fat`.
/// The torso and limb joints keep their place in the rig but produce no blob geometry.
/// Proportions follow the 7.5-heads canon of the blueprint; female pelvis wider, shoulders
/// narrower, more subcutaneous fat; muscle volume from `bp.muscle`.
void addHumanAnatomy(Skeleton& skel, const HumanBlueprint& bp);

/// @brief Skin built after the human measurement sheet ("Koerper_Bauanleitung"): trunk loft
/// of superellipse cross sections, limb tubes from the radius profiles along the joints and
/// the transition shapes of the sheet's surface views (`Skeleton::loft`, TissueLayer::Skin
/// nodes). Scaled to the body through its joints and blueprint proportions. The anatomy
/// layers stay inside (views); the skin surface comes from the loft.
void addHumanSheetSkin(Skeleton& skel, const HumanBlueprint& bp);

/// @brief Loose legwear volume (skin layer, `Clothing::Pants`): a straight tube per leg from
/// below the waist band (heights / stature) down to the hem, riding on hip / knee joints.
void addHumanPants(Skeleton& skel, float stature, float waistBand, float hem, float loose = 1.12f);

/// @brief Colors a surface meshed with `Anatomy::view` = Muscles / Skeleton like an anatomy
/// reference: ivory bones, red muscle bellies with fiber streaks, whitish tendons and
/// aponeuroses toward the muscle ends.
void paintAnatomyView(SurfaceMasks& surf, const Skeleton& skel, AnatomyView view);

/// @brief Human anatomy: small blend radii scaled with the stature (separate arms and legs,
/// defined face), no scales, wrinkles that grow with age, belly sag with fat.
Anatomy deriveHumanAnatomy(const HumanBlueprint& bp);

/// @brief Clothing styles (chosen by age unless set explicitly); `None` is the bare anatomy
/// study of the fantasy modes (no cloth, no shoes).
/// `Pants`: bare torso, legwear from the waist down to `HumanLook::hem` (ragged when
/// `hemJag` > 0), optional belt - the monster references (zombie, demon).
enum class Clothing { Auto, Onesie, ShirtShorts, ShirtTrousers, Cardigan, None, Pants };

/// @brief Colors of a human: skin/hair/eyes plus clothing, zombie and fantasy-mode overlays.
struct HumanLook {
    fuhgl::math::Vec3 skin{0.80f, 0.62f, 0.50f};
    fuhgl::math::Vec3 lips{0.70f, 0.42f, 0.40f};
    fuhgl::math::Vec3 hair{0.30f, 0.20f, 0.12f};
    fuhgl::math::Vec3 iris{0.30f, 0.20f, 0.10f};
    fuhgl::math::Vec3 sclera{0.80f, 0.78f, 0.74f};
    fuhgl::math::Vec3 top{0.25f, 0.35f, 0.55f};     ///< shirt / onesie / cardigan
    fuhgl::math::Vec3 bottom{0.20f, 0.22f, 0.28f};  ///< trousers / shorts
    fuhgl::math::Vec3 shoes{0.12f, 0.10f, 0.09f};
    Clothing clothing = Clothing::ShirtTrousers;
    bool longSleeves = false;
    bool nude = false; ///< no clothing regions: the whole body is painted as skin (anatomy views)
    float hairDensity = 1.f;      ///< < 1 lets the scalp shine through (babies, elderly)
    float roughness = 0.6f;
    // zombie overlays (0 = alive)
    float rot = 0.f;              ///< necrotic skin blotches
    float blood = 0.f;            ///< blood around the mouth/hands, stains on the clothes
    float dirt = 0.f;             ///< grime on clothes
    float torn = 0.f;             ///< clothes torn open (skin shows through)
    fuhgl::math::Vec3 rotColor{0.25f, 0.27f, 0.15f};
    fuhgl::math::Vec3 bloodColor{0.30f, 0.03f, 0.03f};
    fuhgl::math::Vec3 woundColor{0.36f, 0.09f, 0.08f};
    // fantasy mode overlays (see HumanModeParams; 0 = plain human)
    float facialHair = 1.f;       ///< scale of the blueprint's beard (robot: 0)
    float plating = 0.f;          ///< robot: armor shell instead of skin and clothes
    float scar = 0.f;             ///< warrior: scarred, weather-beaten skin
    float vein = 0.f;             ///< vampire: translucent pallor with visible veins
    fuhgl::math::Vec3 plateColor{0.11f, 0.12f, 0.14f};  ///< matte black armor panels
    fuhgl::math::Vec3 seamColor{0.60f, 0.63f, 0.68f};   ///< polished silver panel edges
    fuhgl::math::Vec3 mechColor{0.30f, 0.32f, 0.36f};   ///< actuators in the joint gaps
    fuhgl::math::Vec3 scarColor{0.68f, 0.50f, 0.46f};   ///< pale scar tissue
    fuhgl::math::Vec3 veinColor{0.36f, 0.42f, 0.55f};   ///< blue veins under the skin
    // Clothing::Pants: legwear from the waist band down to the hem (heights / stature)
    float waistBand = 0.555f;     ///< top of the pants
    float hem = 0.35f;            ///< lower edge of the pants
    float hemJag = 0.f;           ///< ragged hem: depth of the torn points (/ stature)
    bool belt = false;            ///< belt at the waist band
    fuhgl::math::Vec3 beltColor{0.42f, 0.36f, 0.16f};
    // demon mode overlays
    float demon = 0.f;            ///< marbled skin (darker patches and veins)
    bool slitPupil = false;       ///< vertical slit pupils (demon, beasts)
    fuhgl::math::Vec3 keratinColor{0.17f, 0.15f, 0.14f}; ///< horns, back spines, claws, hooves
    fuhgl::math::Vec3 wingColor{0.36f, 0.07f, 0.08f};    ///< wing membrane
};

/// @brief Traits -> look: skin tone (light..dark ramp), hair color (blond..black, greying
/// from ~40 y, white at ~80 y), eye color, clothing style by age with seeded colors.
HumanLook deriveHumanLook(const HumanTraits& t, unsigned seed);

/// @brief UV-free per-vertex coloring of a human surface (`extractSurface()` output): body
/// region from the nearest prim (clothing per region, hairline in head space, iris/sclera,
/// lips), cloth fold/skin pore variation from object-space noise, zombie rot/wounds/blood/
/// tears. Multiplies the existing vertex color (curvature shade) by the albedo.
void paintHuman(SurfaceMasks& surf, const Skeleton& skel, const HumanBlueprint& bp,
                const HumanLook& look, const Anatomy& an);

/// @brief Human walking gait: cycle ~ sqrt(g / leg length), stride ~ 0.4 * leg, arm swing;
/// toddlers take quick short steps, the elderly slow short ones.
Gait deriveHumanGait(const HumanBlueprint& bp);

/// @brief Zombie look: grey-green desaturated skin, dark lips, milky eyes, thinned hair,
/// dirty, torn, bloody, desaturated clothes.
HumanLook zombifyLook(const HumanLook& look, const ZombieParams& zp);

// --- 9. fantasy modes (robot, warrior, vampire, demon) -----------------------------------

/// @brief Fantasy modes on the human pipeline. Each one replaces the rules of the three
/// stages (skeleton -> musculature -> skin) and of the locomotion, the way `ZombieParams`
/// replaces them for the creature pipeline.
enum class HumanMode {
    Normal,   ///< plain human (every `mode*()` call is a no-op)
    Robot,    ///< stage 1 = endoskeleton, 2 = actuators, 3 = armor plating
    Warrior,  ///< dense musculature, scars and bone plates growing out of the skin
    Vampire,  ///< elongated graceful skeleton, lean sinewy muscles, alabaster skin
    Demon     ///< monster reference: horns, pointed ears, back spines, tail, hooves, red skin
};

/// @brief Mode switches and how strongly the mode shows (`strength` 0 leaves the human
/// untouched, 1 is its full expression).
struct HumanModeParams {
    HumanMode mode = HumanMode::Normal;
    float strength = 0.7f;         ///< 0 = plain human .. 1 = full mode expression
    unsigned seed = 1u;            ///< which side carries a detail, scar/plate placement
    bool boneArmor = true;         ///< warrior: shoulder/forearm/shin bone plates
    bool exposedMechanics = true;  ///< robot: open joint gaps with visible actuators
    bool wings = false;            ///< demon: membrane wings on the back
};

/// @brief Stage 1 - build of the mode, applied to the finalized skeleton and re-finalized:
/// robot (upright rigid posture, flat actuator housings at the joints, no hair), warrior
/// (broader shoulders, thicker muscle bodies, bone plates on shoulder/forearm/shin), vampire
/// (longer limbs and neck, narrow trunk, high cheekbones, pointed ears, fangs), demon (after
/// the monster reference: joints of tail and wings, horns, muscular build, pointed ears, back
/// spines, claws, hooves, fangs, wing membranes). New nodes are appended, so indices of the
/// human skeleton stay valid.
void modeSkeleton(Skeleton& skel, const HumanModeParams& mp);

/// @brief Stage 2 - layered anatomy of the mode: robot (hard machined blend radii, no fat, no
/// sag, almost no folds), warrior (crisper muscle grooves, more folds, little fat), vampire
/// (thin and sinewy, no fat, more tendon detail), demon (crisp muscle grooves, little fat).
Anatomy modeAnatomy(const Anatomy& an, const HumanModeParams& mp);

/// @brief Stage 3 - surface of the mode: robot (matte black/silver plating, no hair or beard),
/// warrior (bare, weathered skin with pale scars), vampire (bare, alabaster pallor, dark lips,
/// visible veins), demon (marbled red skin, yellow slit-pupil eyes, ragged dark shorts with a
/// belt, dark horns/claws/hooves, dark red wing membranes).
HumanLook modeLook(const HumanLook& look, const HumanModeParams& mp);

/// @brief Locomotion of the mode: robot (stiff, precise, barely breathing), warrior (heavy,
/// long strides), vampire (long, gliding, low lift), demon (heavy, long, swaggering strides).
Gait modeGait(const Gait& gait, const HumanModeParams& mp);

} // namespace fuhglgraphics::procedural
