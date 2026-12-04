#pragma once

/// @file character_asset.hpp
/// @brief Character pipeline, step 1: the data layout of a realtime character asset
/// (humans, zombies and every G32 creature) — design: docs/CHARACTER_PIPELINE.md.
///
/// Data-oriented layout:
/// - one shared topology per LOD; all morph targets (body, face, expressions, zombie decay,
///   pose correctives) are deltas on exactly that topology, so
///   V_final = V_base + sum_i w_i * (V_target,i - V_base) is a pure axpy per target;
/// - hot per-frame data (positions, normals) is SoA in 64-byte aligned float arrays (SIMD
///   axpy over x/y/z separately); cold, static attributes (uv, tangents, skin, color) are AoS
///   and upload untouched;
/// - morph deltas are stored target-major (CPU: dense targets = SIMD axpy, sparse targets =
///   indexed scatter); `character_morph.hpp` packs them vertex-major for the GPU compute pass;
/// - the joint regressor is linear in the vertex positions, so retargeting the skeleton after
///   morphing is J(w) = J_base + sum_i w_i * dJ_i (dJ_i precomputed per target);
/// - bind pose convention of the G32 rig: joint space = mesh space, bind rotations are
///   identity, inverse bind = translate(-J). Inverse binds are also stored as dual
///   quaternions for dual quaternion skinning.

#include <fuhglgraphics/anim/animation.hpp>
#include <fuhglgraphics/procedural/creature.hpp>

#include <fuhgl/math.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <new>
#include <string>
#include <vector>

namespace fuhglgraphics::character {

// --- memory -----------------------------------------------------------------------------

/// @brief Allocator with a fixed alignment (cache line / AVX-512 width) for SoA streams.
template <class T, std::size_t Align = 64>
struct AlignedAllocator {
    using value_type = T;
    template <class U> struct rebind { using other = AlignedAllocator<U, Align>; };
    AlignedAllocator() noexcept = default;
    template <class U> AlignedAllocator(const AlignedAllocator<U, Align>&) noexcept {}
    T* allocate(std::size_t n) {
        if (n > std::numeric_limits<std::size_t>::max() / sizeof(T)) throw std::bad_alloc();
        const std::size_t bytes = ((n * sizeof(T) + Align - 1) / Align) * Align;
        void* p = ::operator new(bytes == 0 ? Align : bytes, std::align_val_t(Align));
        return static_cast<T*>(p);
    }
    void deallocate(T* p, std::size_t) noexcept { ::operator delete(p, std::align_val_t(Align)); }
    template <class U> bool operator==(const AlignedAllocator<U, Align>&) const noexcept { return true; }
    template <class U> bool operator!=(const AlignedAllocator<U, Align>&) const noexcept { return false; }
};

using FloatStream = std::vector<float, AlignedAllocator<float>>;

// --- dual quaternions -------------------------------------------------------------------

/// @brief Unit dual quaternion (rigid transform): real = rotation, dual = 0.5 * t * real.
struct DualQuat {
    fuhgl::math::Quat real{0.f, 0.f, 0.f, 1.f};
    fuhgl::math::Quat dual{0.f, 0.f, 0.f, 0.f};

    static DualQuat fromRotationTranslation(const fuhgl::math::Quat& r, const fuhgl::math::Vec3& t);
    /// @brief Composition: (a * b) applies b first, then a (like matrices).
    DualQuat operator*(const DualQuat& b) const;
    fuhgl::math::Vec3 translation() const;
    fuhgl::math::Vec3 transformPoint(const fuhgl::math::Vec3& p) const;
    fuhgl::math::Mat4 toMat4() const;
};

// --- vertex data ------------------------------------------------------------------------

/// @brief 4 joint influences per vertex: joint indices (uint16, up to 65535 joints) and
/// unorm16 weights that sum to exactly 65535 (16 bytes, uploads as uvec2 + uvec2).
struct SkinInfluence {
    std::array<std::uint16_t, 4> joint{0, 0, 0, 0};
    std::array<std::uint16_t, 4> weight{65535, 0, 0, 0};
    float weightF(int k) const { return static_cast<float>(weight[static_cast<std::size_t>(k)]) * (1.f / 65535.f); }
};
static_assert(sizeof(SkinInfluence) == 16, "SkinInfluence must stay 16 bytes");

/// @brief Coarse anatomical region per vertex: drives wrinkle masks, SSS width, eye shader
/// and the LOD feature cut (hands/face keep detail normals longest).
enum class BodyRegion : std::uint8_t { Body = 0, Face = 1, Scalp = 2, Eye = 3, Hand = 4, Foot = 5,
                                       Bone = 6, Wound = 7,
                                       Hair = 8 ///< strand ribbons (tangent = strand direction)
};

/// @brief Static + morphable streams of one LOD (one shared topology for all targets).
struct MeshStreams {
    std::uint32_t vertexCount = 0;
    FloatStream px, py, pz;                       ///< bind positions (SoA, morph hot path)
    FloatStream nx, ny, nz;                       ///< bind normals (SoA, unit length)
    std::vector<fuhgl::math::Vec4> tangent;       ///< xyz = unit tangent (dP/du; hair: strand direction), w = handedness +-1
    std::vector<fuhgl::math::Vec2> uv;            ///< cylindrical body unwrap (u wraps)
    std::vector<std::uint32_t> color;             ///< RGBA8 vertex paint (albedo * curvature shade)
    std::vector<SkinInfluence> skin;              ///< 4 influences per vertex
    std::vector<std::uint8_t> material;           ///< procedural::SurfaceMaterial per vertex
    std::vector<BodyRegion> region;               ///< anatomical region per vertex
    /// @brief Wrinkle zone masks, RGBA8 x 2 (channel order = `WrinkleChannel`): the mesh is
    /// UV-free (cylindrical unwrap overlaps limbs), so the masks live on the dense LOD0
    /// vertices and are interpolated per pixel; zero away from the face.
    std::vector<std::uint32_t> wrinkleMask0, wrinkleMask1;
    /// @brief Baked surface terms, RGBA8: r = cavity (1 = open, <1 = crease, specular
    /// occlusion), g = ambient occlusion (SDF cone AO), b = translucency (thin parts: ears,
    /// nose wings, fingers), a = roughness offset (0.5 = none; lips/wet wounds glossier).
    std::vector<std::uint32_t> surface;
    std::vector<std::uint32_t> indices;           ///< triangle list (CCW)
    fuhgl::math::Vec3 boundsMin{0.f, 0.f, 0.f}, boundsMax{0.f, 0.f, 0.f};

    std::uint32_t triangleCount() const { return static_cast<std::uint32_t>(indices.size() / 3); }
    fuhgl::math::Vec3 position(std::uint32_t v) const { return {px[v], py[v], pz[v]}; }
    fuhgl::math::Vec3 normal(std::uint32_t v) const { return {nx[v], ny[v], nz[v]}; }
    /// @brief Resizes every per-vertex stream to `n` vertices.
    void resize(std::uint32_t n);
};

// --- morph targets ----------------------------------------------------------------------

/// @brief What a morph target controls (UI grouping + which systems may drive it).
enum class MorphCategory : std::uint8_t {
    Body = 0,        ///< stature, weight, muscle, age, sex (user/editor sliders)
    Face = 1,        ///< static facial features (jaw, brow ridge, nose)
    Expression = 2,  ///< animated facial expressions (drive the wrinkle maps)
    Zombie = 3,      ///< zombie decay (emaciation, deeper wounds)
    Corrective = 4   ///< pose-space deformation targets (driven by joint angles)
};

/// @brief Storage of a target's deltas inside a LOD's `MorphDeltas`.
enum class MorphStorage : std::uint8_t {
    Dense = 0,  ///< one delta per vertex (no index; SIMD axpy over the whole stream)
    Sparse = 1  ///< only affected vertices (ascending vertex indices; indexed scatter)
};

/// @brief LOD-independent description of one morph target.
struct MorphTargetInfo {
    std::string name;
    MorphCategory category = MorphCategory::Body;
    float minWeight = 0.f;      ///< slider range (negative = extrapolation allowed)
    float maxWeight = 1.f;
    float defaultWeight = 0.f;
    /// @brief Wrinkle map channel driven by this target: mask texture (0/1) * 4 + RGBA
    /// channel, -1 = none (see `WrinkleChannel`).
    std::int8_t wrinkleChannel = -1;
};

/// @brief Wrinkle mask channel assignment (two RGBA masks, step 3 pixel shader).
enum class WrinkleChannel : std::int8_t {
    None = -1,
    Forehead = 0,      ///< mask0.r  brow raise
    Glabella = 1,      ///< mask0.g  frown (corrugator)
    NasolabialL = 2,   ///< mask0.b  smile left
    NasolabialR = 3,   ///< mask0.a  smile right
    CrowsFeetL = 4,    ///< mask1.r  blink/squint left
    CrowsFeetR = 5,    ///< mask1.g  blink/squint right
    ChinNeck = 6,      ///< mask1.b  jaw open (mentalis + neck folds)
    Reserved = 7       ///< mask1.a
};

/// @brief Per-target range inside the delta arrays of one LOD.
struct MorphRange {
    MorphStorage storage = MorphStorage::Sparse;
    std::uint32_t offset = 0;   ///< first delta
    std::uint32_t count = 0;    ///< number of deltas (= vertexCount for Dense)
    float maxDisplacement = 0.f;///< max |delta position| (bounds growth / culling slack)
};

/// @brief Target-major morph deltas of one LOD (all targets concatenated, SoA).
/// `vertex` holds the vertex index of every delta of a Sparse target; for Dense targets
/// the delta at offset + v belongs to vertex v and `vertex` keeps v as well (uniform walk).
struct MorphDeltas {
    std::vector<MorphRange> ranges;     ///< parallel to CharacterAsset::morphTargets
    std::vector<std::uint32_t> vertex;
    FloatStream dpx, dpy, dpz;          ///< position deltas (V_target - V_base)
    FloatStream dnx, dny, dnz;          ///< normal deltas (renormalized after blending)
    std::size_t deltaCount() const { return vertex.size(); }
};

// --- skeleton ---------------------------------------------------------------------------

/// @brief Body side of a joint (mirroring, symmetric editing).
enum class JointSide : std::uint8_t { Center = 0, Left = 1, Right = 2 };

/// @brief Joint hierarchy in topological order (parent index < child index), SoA.
struct SkeletonData {
    std::vector<std::string> names;
    std::vector<std::int16_t> parent;           ///< -1 = root
    std::vector<std::int16_t> primaryChild;     ///< bone direction child, -1 = inherits rotation
    std::vector<std::int16_t> mirror;           ///< L<->R partner (self for center joints)
    std::vector<procedural::BodyPart> part;
    std::vector<JointSide> side;
    std::vector<fuhgl::math::Vec3> bindPos;     ///< model-space bind positions
    std::vector<fuhgl::math::Vec3> bindLocal;   ///< bindPos[i] - bindPos[parent] (root: bindPos)
    std::vector<fuhgl::math::Mat4> inverseBind; ///< translate(-bindPos) (bind rotation = identity)
    std::vector<DualQuat> inverseBindDQ;        ///< same as dual quaternions (DQS)

    std::size_t jointCount() const { return names.size(); }
    int find(const std::string& name) const;
    /// @brief Recomputes bindLocal / inverseBind / inverseBindDQ from bindPos.
    void updateBindData();
};

/// @brief Sparse linear joint regressor: J_j = sum_k weight[k] * V[vertex[k]] for k in
/// [offset[j], offset[j+1]). Built from a weighted vertex cluster (ring) around each joint,
/// minimum-norm corrected so it reproduces the bind joints exactly (affine invariant:
/// weights sum to 1, so translating the mesh translates the joints).
struct JointRegressor {
    std::vector<std::uint32_t> offset;   ///< jointCount + 1
    std::vector<std::uint32_t> vertex;
    std::vector<float> weight;
};

/// @brief Pose-space deformation driver (step 2, PSD): the corrective target fades in while
/// the bone direction (joint -> primaryChild, in the parent joint's frame) moves from the
/// bind direction toward `poseDir`; weight = smoothstep(dotStart, dotFull, dot(bone, poseDir)).
/// One driver per corrective target (the GPU driver pass writes one weight per driver).
struct PoseDriver {
    std::string name;              ///< e.g. "elbowL_flex"
    std::int16_t joint = -1;       ///< driving joint (its bone: joint -> primaryChild)
    std::uint16_t target = 0;      ///< corrective morph target index
    fuhgl::math::Vec3 poseDir{0.f, -1.f, 0.f}; ///< parent-local unit bone direction at full weight
    float dotStart = 0.9f;         ///< dot(bone, poseDir) where the corrective starts (bind pose)
    float dotFull = 1.f;           ///< dot(bone, poseDir) where it reaches weight 1
    fuhgl::math::Quat localRotation{}; ///< local joint rotation of the sculpted corrective pose
};

// --- materials --------------------------------------------------------------------------

/// @brief GPU texture formats of the material maps (BC7 albedo/masks, BC5 normals).
enum class TextureFormat : std::uint8_t { RGBA8_sRGB = 0, RGBA8 = 1, BC7_sRGB = 2, BC7 = 3, BC5 = 4, BC4 = 5 };

/// @brief Material map slots of the skin/eye shaders (step 3). The generated characters
/// carry albedo, base normals, cavity/AO and wrinkle masks on their dense vertices (no
/// unique UV atlas); `Albedo`, `Normal`, `RoughCavityAo` and the mask slots are for authored
/// assets with a UV atlas. Generated assets use DetailNormal, WrinkleNormal, IrisAlbedo and
/// IrisHeight (`character_textures.hpp` creates them procedurally).
enum class MaterialSlot : std::uint8_t {
    Albedo = 0,          ///< BC7 sRGB: base color (authored assets)
    Normal = 1,          ///< BC5: tangent-space base normal (authored assets)
    RoughCavityAo = 2,   ///< BC7: r = roughness, g = cavity, b = AO (authored assets)
    DetailNormal = 3,    ///< BC5: tiling micro-normal (pores), triplanar in bind space
    WrinkleNormal = 4,   ///< BC5: tiling crease normal, oriented per wrinkle zone
    WrinkleMask0 = 5,    ///< BC7: forehead / glabella / nasolabial L / R (authored assets)
    WrinkleMask1 = 6,    ///< BC7: crow's feet L / R, chin-neck (authored assets)
    IrisAlbedo = 7,      ///< BC7 sRGB: iris + limbus + pupil (eye shader)
    IrisHeight = 8,      ///< BC4: iris depth for parallax occlusion mapping
    Count = 9
};

/// @brief One (streamable) material map.
struct TextureDesc {
    MaterialSlot slot = MaterialSlot::Albedo;
    TextureFormat format = TextureFormat::BC7_sRGB;
    std::uint32_t width = 0, height = 0;
    std::uint8_t mipCount = 1;
    float tiling = 1.f;          ///< uv scale (detail normals tile, the rest is 1)
    std::string streamingKey;    ///< asset-database key of the texture payload
};

/// @brief Bytes of a texture incl. its mip chain (block compressed: 4x4 blocks).
std::uint64_t textureBytes(const TextureDesc& t);

/// @brief Skin shading parameters (dual-lobe GGX + separable SSSS profile).
struct SkinMaterial {
    float lobeRoughness0 = 0.55f;   ///< broad lobe (skin micro structure)
    float lobeRoughness1 = 0.22f;   ///< sharp lobe (oily film)
    float lobeMix = 0.1f;           ///< weight of the sharp lobe
    float specularF0 = 0.028f;      ///< IOR ~1.4
    float sssWidth = 0.012f;        ///< scatter radius in world units (meters)
    fuhgl::math::Vec3 scatterFalloff{1.0f, 0.37f, 0.3f}; ///< per channel (red scatters furthest)
    fuhgl::math::Vec3 scatterStrength{0.48f, 0.41f, 0.28f}; ///< SSSS kernel strength per channel
    float detailNormalStrength = 0.6f;
    float detailTiling = 55.f;      ///< detail repeats per meter (bind space triplanar)
    float wrinkleTiling = 70.f;     ///< wrinkle crease repeats per meter (head space)
    float detailFadeStart = 2.f;    ///< meters: detail normals start fading
    float detailFadeEnd = 10.f;     ///< meters: detail normals gone (LOD cut)
    float cavityStrength = 1.f;
    float wrinkleStrength = 1.f;
    float translucency = 1.f;       ///< back-lit transmission of thin parts (ears, nose, fingers)
    float freckles = 0.f;           ///< 0..1 freckle density on nose/cheeks (light skin, seeded)
    float redness = 0.35f;          ///< 0..1 flush on cheeks, nose tip, ears, around the mouth
    float mottle = 0.5f;            ///< 0..1 low-frequency tone variation (skin is never uniform)
    fuhgl::math::Vec3 headCenter{0.f, 1.6f, 0.f}; ///< bind-space origin of the wrinkle projection
    /// @brief Crease direction per wrinkle channel (radians in the bind-space xy plane, face
    /// toward +Z): forehead/chin horizontal, glabella vertical, nasolabial along the fold,
    /// crow's feet fanning out from the eye corner.
    std::array<float, 8> wrinkleAngle{0.f, 1.5708f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
};

/// @brief Eye shading parameters (separate cornea / iris, POM, tearline AO).
struct EyeMaterial {
    fuhgl::math::Vec3 irisColor{0.30f, 0.20f, 0.10f};  ///< linear
    fuhgl::math::Vec3 scleraColor{0.80f, 0.78f, 0.74f};
    fuhgl::math::Vec3 centerL{-0.03f, 1.6f, 0.08f};    ///< bind-space eyeball centers
    fuhgl::math::Vec3 centerR{0.03f, 1.6f, 0.08f};
    float eyeRadius = 0.012f;        ///< eyeball radius (world units)
    float irisRadius = 0.5f;         ///< iris disc radius / eye radius (limbus circle)
    float pupilRadius = 0.35f;       ///< pupil radius / iris radius
    float irisDepth = 0.07f;         ///< POM depth of the iris below the limbus plane / eye radius
    float corneaIor = 1.376f;
    float corneaRoughness = 0.02f;
    float limbusWidth = 0.035f;
    float tearlineAo = 0.55f;        ///< darkening along the lids
    float milkiness = 0.f;           ///< zombie: clouded cornea 0..1
};

/// @brief Zombie overlay shading (rot/blood/wet wounds on top of the skin shader).
struct ZombieMaterial {
    float decay = 0.f;
    fuhgl::math::Vec3 rotColor{0.25f, 0.27f, 0.15f};
    fuhgl::math::Vec3 bloodColor{0.30f, 0.03f, 0.03f};
    fuhgl::math::Vec3 woundColor{0.36f, 0.09f, 0.08f};
    float woundWetness = 0.7f;       ///< roughness reduction inside wounds
};

/// @brief Material set of a character.
struct CharacterMaterials {
    std::vector<TextureDesc> textures;   ///< one per used MaterialSlot
    SkinMaterial skin;
    EyeMaterial eye;
    ZombieMaterial zombie;
    const TextureDesc* find(MaterialSlot s) const;
};

// --- LODs, animation, asset -------------------------------------------------------------

/// @brief Shader features a LOD may use (the renderer masks passes/permutations with it).
enum LodFeature : std::uint32_t {
    LodSsss = 1u << 0,          ///< screen-space subsurface scattering
    LodDetailNormals = 1u << 1, ///< tiling micro normals
    LodWrinkles = 1u << 2,      ///< wrinkle map blending
    LodDualLobe = 1u << 3,      ///< second specular lobe
    LodPsd = 1u << 4,           ///< pose-space correctives
    LodExpressions = 1u << 5,   ///< expression morphs (face animation)
    LodEyePom = 1u << 6,        ///< parallax iris
    LodDqs = 1u << 7            ///< dual quaternion skinning (else linear blend)
};

/// @brief One level of detail: own topology + deltas of every target on it.
struct CharacterLod {
    float maxDistance = 1e9f;    ///< use this LOD up to this camera distance (meters)
    std::uint32_t features = 0;  ///< LodFeature bits
    MeshStreams mesh;
    MorphDeltas morphs;
};

/// @brief Baked animation clip + locomotion metadata (root speed for blending/matching).
struct CharacterClip {
    anim::AnimationClip clip;    ///< one TRS channel per joint (names = joint names)
    float rootSpeed = 0.f;       ///< in-place locomotion speed (m/s) this clip represents
    bool loop = true;
};

/// @brief Which generator built the asset.
enum class CharacterKind : std::uint8_t { Human = 0, Creature = 1 };

/// @brief Complete realtime character: skeleton, LOD chain with shared morph table, joint
/// regressor, pose drivers, materials and clips.
struct CharacterAsset {
    CharacterKind kind = CharacterKind::Human;
    bool zombie = false;
    std::string name;
    unsigned seed = 1u;
    SkeletonData skeleton;
    std::vector<MorphTargetInfo> morphTargets;  ///< shared by all LODs
    std::vector<CharacterLod> lods;             ///< LOD0 = finest
    JointRegressor regressor;                   ///< on LOD0 vertices
    std::vector<fuhgl::math::Vec3> jointDeltas; ///< targets x joints: regressor * target deltas
    std::vector<PoseDriver> poseDrivers;        ///< PSD drivers (correctives are morph targets)
    CharacterMaterials materials;
    std::vector<CharacterClip> clips;

    int findMorph(const std::string& name) const;
    int findClip(const std::string& name) const;
    /// @brief LOD for a camera distance (first LOD whose maxDistance covers it).
    int selectLod(float distance) const;
    /// @brief Joint delta of target t at joint j.
    const fuhgl::math::Vec3& jointDelta(std::size_t t, std::size_t j) const {
        return jointDeltas[t * skeleton.jointCount() + j];
    }
};

} // namespace fuhglgraphics::character
