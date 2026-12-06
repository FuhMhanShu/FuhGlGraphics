#pragma once

/// @file creature.hpp
/// @brief G30: modular procedural creatures (quadrupeds, reptiles). A `Skeleton` is a graph of
/// nodes (name, parent, offset, radius, ellipsoid scale, `BodyPart`); `finalize()` bakes it into
/// world-space primitives (one ellipsoid per node + one tapered capsule per parent link, each
/// with a broadphase AABB — cache-friendly linear evaluation). `creatureSdf()` joins the prims
/// with the G29 `sdf::smoothMin` and modulates the field with G24 simplex noise (scales/ribs/
/// folds directly in the geometry). `meshCreature()` meshes the field via G25 marching cubes,
/// computes analytic normals from the SDF gradient (finite differences), per-vertex curvature
/// (SDF Laplacian) into the vertex color channel (the G-buffer pass multiplies vColor into
/// albedo, so creases darken automatically) and a seamless cylindrical UV unwrap.
/// `bakeCreatureMaps()` bakes albedo + tangent-space normal maps from 3D object-space noise.
/// Pure CPU, deterministic per seed; no GL needed for generation.

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

/// @brief Body-part classification (drives blend strength / texturing accents).
/// `ArmUpper/ArmLower/Hand` are free (non-weight-bearing) limbs (humans): the gait solver
/// swings them instead of planting them; `Hair` is a hair volume (human head hair).
/// `Bone` = exposed bone inside zombie wounds (ribs, stripped limb bones, teeth): united after
/// all carving, so it stays visible where the flesh was torn away.
enum class BodyPart { Torso, Neck, Head, Jaw, LegUpper, LegLower, Foot, Tail, Horn, Fin, Eye,
                      ArmUpper, ArmLower, Hand, Hair, Bone };

/// @brief Tissue layer of an anatomical node (bodies modelled from the skeleton outward):
/// `Body` = the classic blob primitive (contributes to every layer, as before); `Skeletal` =
/// a real bone (bone layer, shows through the skin where it is subcutaneous); `Muscle` = a
/// muscle belly (muscle layer; the skin is its smooth hull); `Fat` = a subcutaneous fat pad
/// (skin layer only).
enum class TissueLayer : std::uint8_t { Body = 0, Skeletal = 1, Muscle = 2, Fat = 3,
                                        DeepBone = 4, ///< bone under the muscles: views only, never shapes the skin
                                        Skin = 5      ///< transition shape of a lofted skin (`LoftSkin`): skin only
};

/// @brief Skin surface lofted from measured cross sections (the human measurement sheet):
/// the trunk joins superellipse slices bottom -> top, the limbs are round tubes along joint
/// pairs with a radius profile; `TissueLayer::Skin` prims (shoulders, breasts, buttocks) and
/// the hands / feet of the tissue body blend in. Replaces the muscle hull as the skin.
struct LoftSkin {
    struct Slice { float y, halfWidth, halfDepth, zMid; }; ///< rest frame, ascending y
    std::vector<Slice> trunk;
    float exponent = 2.3f;              ///< superellipse exponent of the slices
    int spine[4] = {-1, -1, -1, -1};    ///< joints the trunk rides on, bottom -> top
    fuhgl::math::Vec3 spineRest[4]{};   ///< their rest positions
    struct Tube {
        int a = -1, b = -1;             ///< joints at t = 0 and t = 1
        float r[9]{};                   ///< radius at t = i / 8
        float dz[9]{};                  ///< forward offset of the axis at t = i / 8
    };
    std::vector<Tube> tubes;
    float blendK = 0.02f;               ///< union radius of trunk and tubes
    float shapeK = 0.03f;               ///< union radius of the Skin-layer shapes
    float endK = 0.012f;                ///< union radius of hands and feet
};

/// @brief One skeleton node. Body axis = +Z (head forward), up = +Y. `offset` is relative to
/// the parent node (translation only, parents accumulate).
struct SkeletonNode {
    std::string name;
    int parent = -1;                        ///< -1 = root
    fuhgl::math::Vec3 offset{0.f, 0.f, 0.f};///< relative to parent
    float radius = 0.3f;                    ///< base radius of the node's ellipsoid
    fuhgl::math::Vec3 ellipsoid{1.f, 1.f, 1.f}; ///< ellipsoid radii multiplier (x,y,z)
    float blend = 1.f;                      ///< smooth-min weight factor for this node
    BodyPart part = BodyPart::Torso;
    /// @brief false: no link capsule to the parent (small surface features such as lips,
    /// eyelids, nostril wings that must not grow a tube out of the skull). Such features are
    /// united after the carved sockets, so eyelids survive the eye-socket carving.
    bool linkToParent = true;
    /// @brief true: the node's ellipsoid is CARVED out of the body (smooth subtraction —
    /// eye sockets, mouth slit, nostrils, ear concha); it never links, colors or skins.
    bool carve = false;
    /// @brief carve node that is a large open zombie wound (ragged edge, flesh coloring).
    bool wound = false;
    /// @brief true: an unlinked node (`linkToParent == false`) that is still part of the base
    /// body (blended with the skin radius, carved by sockets) instead of a surface overlay
    /// united after the carving. Used for skull/face volumes that must not get a link capsule.
    bool structural = false;
    /// @brief tissue layer (see TissueLayer); non-Body nodes are never overlays.
    TissueLayer layer = TissueLayer::Body;
    /// @brief >= 0: the node's capsule runs to this node instead of the parent (a muscle from
    /// its origin on one bone to its insertion on another; each end moves with its own joint).
    int linkTo = -1;
    /// @brief true: the node creates no primitive (a rig joint whose shape comes from the
    /// anatomy layers attached to it).
    bool noGeometry = false;
    /// @brief joint that skins the node's primitives (-1 = the node itself for its ellipsoid,
    /// the parent for its link capsule).
    int skinJoint = -1;
    /// @brief muscle profile: tendon radius / belly radius at the capsule ends (1 = uniform).
    float tendon = 1.f;
    /// @brief carve node subtracted AFTER the overlays (lids, lips) and before the eyeballs:
    /// openings cut through surface features, e.g. the almond eye fissure between the lids.
    bool lateCarve = false;
};

/// @brief Skeleton graph; `finalize()` computes world positions and the primitive list.
class Skeleton {
public:
    /// @brief Adds a node (parents must be added before children). Returns the node index.
    int addNode(const std::string& name, int parent, const fuhgl::math::Vec3& offset,
                float radius, const fuhgl::math::Vec3& ellipsoid, BodyPart part,
                float blend = 1.f);

    /// @brief World-space primitive: an ellipsoid at `a` (radii = `ra` * `ell`) when
    /// `capsule == false`, or a tapered capsule from `a` to `b` (radii `ra`..`rb`).
    /// `aabbMin/aabbMax` is the broadphase box (already expanded by the max blend radius).
    /// A capsule (link child -> parent) carries the *parent's* body part: the segment between
    /// knee and foot is the shin (LegLower), not the foot — so keratin/clothing masks stay on
    /// the parts they belong to. `node` is the skeleton node that created the prim.
    struct Prim {
        fuhgl::math::Vec3 a{0.f, 0.f, 0.f}, b{0.f, 0.f, 0.f};
        float ra = 0.f, rb = 0.f;
        bool capsule = false;
        fuhgl::math::Vec3 ell{1.f, 1.f, 1.f};
        float blend = 1.f;
        BodyPart part = BodyPart::Torso;
        int node = -1;
        bool carve = false; ///< subtractive feature (see SkeletonNode::carve)
        bool overlay = false; ///< unlinked surface feature: united AFTER the carving (lids, lips)
        bool wound = false;   ///< carve prim of a large open wound (SkeletonNode::wound)
        bool lateCarve = false; ///< carve after the overlays (SkeletonNode::lateCarve)
        TissueLayer layer = TissueLayer::Body;
        float tendon = 1.f;     ///< muscle capsule: tendon / belly radius at the ends
        int skinJoint = -1;     ///< joint skinning this prim
        fuhgl::math::Vec3 aabbMin{0.f, 0.f, 0.f}, aabbMax{0.f, 0.f, 0.f};
    };

    /// @brief computes world positions + prims; moves tissue nodes (TissueLayer != Body)
    /// behind all other nodes first (indices of the other nodes never change)
    void finalize();
    bool finalized() const { return m_finalized; }
    /// @brief Rig joints = the leading non-tissue nodes [0, jointCount()); tissue nodes
    /// (bones, muscles, fat of anatomical bodies) hang on joints but are no joints themselves.
    int jointCount() const { return m_jointCount; }
    fuhgl::math::Vec3 worldPos(int node) const;
    const std::vector<Prim>& prims() const { return m_prims; }
    /// @brief Bounds over all prim AABBs.
    void bounds(fuhgl::math::Vec3& mn, fuhgl::math::Vec3& mx) const;

    std::vector<SkeletonNode> nodes;
    /// @brief optional lofted skin (shared, copied with poses: the tubes follow the posed
    /// joints, the trunk follows the posed spine)
    std::shared_ptr<const LoftSkin> loft;
    /// @brief Thin skin sheet spanned between joints (wing membrane): a triangle fan from
    /// `ring[0]` over the posed joint positions, `halfThickness` on each side. Skin view only;
    /// the joints are rig joints, so the membrane bends with them.
    struct Membrane {
        std::vector<int> ring;
        float halfThickness = 0.005f;
    };
    std::vector<Membrane> membranes;

private:
    std::vector<fuhgl::math::Vec3> m_world;
    std::vector<Prim> m_prims;
    bool m_finalized = false;
    int m_jointCount = 0;
};

/// @brief Parameters of a creature: SDF blending + noise detail + texture palette.
struct CreatureParams {
    unsigned seed = 1u;
    float smoothK = 0.22f;        ///< smooth-min radius (organic muscle/skin transitions)
    float detailAmp = 0.02f;      ///< 3D-noise modulation amplitude on the SDF (world units)
    float detailFreq = 6.f;       ///< noise frequency of the geometry detail
    int detailOctaves = 2;
    float scaleFreq = 9.f;        ///< scale-cell frequency for the baked texture (object space)
    float stripeFreq = 1.4f;      ///< stripes along the body axis (per world unit z)
    float bumpStrength = 1.5f;    ///< normal-map strength of the baked detail
    fuhgl::math::Vec3 bodyColor{0.42f, 0.40f, 0.30f};
    fuhgl::math::Vec3 bellyColor{0.72f, 0.66f, 0.52f};
    fuhgl::math::Vec3 accentColor{0.50f, 0.22f, 0.15f}; ///< stripes / horns
    float roughness = 0.55f;
};

/// @brief The creature SDF (negative inside): smooth-min of all prims + noise detail.
float creatureSdf(const Skeleton& skel, const CreatureParams& pr, const fuhgl::math::Vec3& p);

/// @brief Meshes the creature SDF over its bounds + margin at `resolution`^3 via G25 marching
/// cubes. Vertex normals = analytic SDF gradient; vertex color = `baseColor` * curvature shade
/// (Laplacian of the SDF, concave creases darker); uv = cylindrical unwrap around the body
/// axis (+Z): u = angle in the XY plane, v = z normalized to the bounds.
struct CreatureMesh {
    fuhgl::render::MeshData mesh;
    fuhgl::math::Vec3 bmin{0.f, 0.f, 0.f}, bmax{0.f, 0.f, 0.f};
};
CreatureMesh meshCreature(const Skeleton& skel, const CreatureParams& pr, int resolution,
                          const fuhgl::math::Vec3& baseColor = {1.f, 1.f, 1.f},
                          float curvatureGain = 6.f);

/// @brief CPU-baked texture maps (RGBA8, `size` x `size`): albedo from 3D object-space noise
/// (belly lighter, stripes on the back, scale-cell grooves via worley, fbm variation) and a
/// tangent-space normal map from the same height field. Seamless in u (noise evaluated at the
/// reconstructed 3D surface point, u wraps the full circle).
struct CreatureMaps {
    int size = 0;
    std::vector<unsigned char> albedo;  ///< RGBA8, size*size*4
    std::vector<unsigned char> normal;  ///< RGBA8 tangent-space normal map, size*size*4
    fuhgl::math::Vec3 bmin{0.f, 0.f, 0.f}, bmax{0.f, 0.f, 0.f};
};
CreatureMaps bakeCreatureMaps(const Skeleton& skel, const CreatureParams& pr, int size);

// --- presets ---------------------------------------------------------------------
/// @brief Dog-like quadruped: torso, neck, head + jaw + horns, 4 legs (upper/lower/foot), tail.
Skeleton makeQuadruped();
/// @brief Lizard-like reptile: flat wide torso, splayed legs, long tail, flat head + jaw.
Skeleton makeReptile();

} // namespace fuhglgraphics::procedural
