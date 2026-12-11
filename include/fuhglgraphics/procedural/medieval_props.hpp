#pragma once

/// @file medieval_props.hpp
/// @brief PA-2b: standalone procedural medieval props (furniture, doors, tools,
/// containers, lighting) with PBR material slots, a LOD chain, articulated parts,
/// sockets, collider hints and light hints. CPU only: no GL context, no world
/// generator, no scene/ECS/prefab/editor types. Consumers (e.g. an asset/generator
/// catalog) upload the per-slot MeshData and attach their own behavior.
///
/// Conventions: meters, Y up, +Z is the front of the object, base pivot at y = 0
/// (wall-mounted props: the wall plane is z = 0). Every part's mesh is in that
/// part's local space (pivot at the origin); in the rest pose the part sits at
/// `pivot`. Vertex colors carry the final base color (material color, wood tone,
/// per-plank variation and wear), so a renderer can use a white albedo and only
/// apply the slot's metallic / roughness / emissive values.

#include "game_assets.hpp"

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

/// Bump when any generated geometry or metadata changes for the same parameters.
inline constexpr unsigned kMedievalPropGeneratorVersion = 1;

enum class MedievalPropFamily { Furniture, Door, Tool, Container, Lighting };

/// Stable order; values are serializable. Append new kinds at the end only.
enum class MedievalPropKind {
    // furniture
    TrestleTable = 0, Bench, Stool, Chair, Bed, Shelf,
    // doors
    PlankDoor, ArchedDoor, Trapdoor, Portcullis,
    // tools
    Hammer, Axe, Pitchfork, Shovel, Anvil,
    // containers
    Barrel, Chest, Crate, Bucket, Sack,
    // lighting
    Candlestick, Lantern, WallTorch, Brazier, Chandelier,
};
inline constexpr int kMedievalPropKindCount = 25;

/// "trestle_table", "plank_door", ... (stable keys; nullptr for invalid values).
const char* medievalPropKindName(MedievalPropKind kind);
/// Inverse of medievalPropKindName().
bool medievalPropKindFromName(const char* name, MedievalPropKind& out);
/// "furniture", "door", "tool", "container", "lighting".
const char* medievalPropFamilyName(MedievalPropFamily family);
MedievalPropFamily medievalPropFamilyOf(MedievalPropKind kind);

/// Surface materials admissible for the medieval profile (no glass, steel,
/// plastic or concrete: lantern windows are thin horn).
enum class PropMaterial { Wood = 0, Iron, Bronze, Stone, Cloth, Leather, Wax, Straw, Horn, Rope, Flame };
inline constexpr int kPropMaterialCount = 11;
const char* propMaterialName(PropMaterial material);

/// Wood species variant of the Wood slot.
enum class WoodTone { Oak = 0, Pine, Walnut };

struct MedievalPropParams {
    MedievalPropKind kind = MedievalPropKind::Chest;
    unsigned seed = 1;
    float scale = 1.f;        ///< 0.25..4, uniform around the base pivot
    float variation = .5f;    ///< 0..1, how far the seed moves dimensions/proportions
    float wear = .25f;        ///< 0..1, darkening, desaturation, rust/soot tint
    WoodTone wood = WoodTone::Oak;
    int radialSegments = 16;  ///< 6..48, round-part detail of LOD 0
    int lodCount = 3;         ///< 1..3 (LOD 1: half detail, no small fittings; LOD 2: proxy)
    bool lit = true;          ///< lighting props: include the emissive flame geometry
};

/// PBR description of one material slot (renderer-agnostic data).
struct PropMaterialSlot {
    PropMaterial material = PropMaterial::Wood;
    std::string name;         ///< stable slot key, e.g. "wood", "iron"
    fuhgl::math::Vec3 baseColor{1, 1, 1}; ///< representative color (vertex colors vary around it)
    float metallic = 0, roughness = .8f;
    fuhgl::math::Vec3 emissive{};
};

/// One LOD of one part: meshes indexed like MedievalPropData::materials
/// (an empty MeshData means the slot is unused by this part/LOD).
struct PropPartLod {
    std::vector<fuhgl::render::MeshData> slots;
};

enum class PropJoint { Fixed, Hinge, Slide };

/// Rigid part of a prop. Doors, trapdoors and chest lids are separate hinged
/// parts; a portcullis grille slides. The consumer animates the transform
/// translate(pivot) * rotate(axis, angle) (Hinge, radians) or
/// translate(pivot + axis * offset) (Slide, meters), limits in that unit.
struct PropPart {
    std::string name;         ///< "body", "frame", "leaf", "lid", "grille"
    PropJoint joint = PropJoint::Fixed;
    fuhgl::math::Vec3 pivot{};
    fuhgl::math::Vec3 axis{0, 1, 0};
    float minLimit = 0, maxLimit = 0;
    std::vector<PropPartLod> lods; ///< size == lodCount
};

struct PropLodInfo {
    float screenFraction = 0; ///< switch below this projected-height fraction (LodMesh::defaultDistances)
    unsigned triangles = 0;
};

/// Simple collision hint (geometry only, no physics). Box: halfExtents; Cylinder:
/// Y-axis, radius = halfExtents.x, half height = halfExtents.y.
struct PropCollider {
    enum class Shape { Box, Cylinder } shape = Shape::Box;
    std::string part;         ///< owning part name (collider moves with it)
    fuhgl::math::Vec3 center{}, halfExtents{};
};

/// Light suggestion for lighting props. Nothing is created automatically.
struct PropLightHint {
    fuhgl::math::Vec3 position{};
    fuhgl::math::Vec3 color{1.f, .62f, .28f};
    float intensity = 1.f;
    float radius = 4.f;
    bool flicker = true;
};

struct MedievalPropData {
    std::string id;           ///< stable key "medieval/<family>/<kind>"
    MedievalPropKind kind = MedievalPropKind::Chest;
    MedievalPropFamily family = MedievalPropFamily::Container;
    unsigned generatorVersion = kMedievalPropGeneratorVersion;
    std::vector<PropMaterialSlot> materials; ///< only used slots, in PropMaterial order
    std::vector<PropPart> parts;             ///< parts[0] is the root ("body"/"frame")
    std::vector<PropLodInfo> lods;
    AssetBounds bounds;                      ///< rest pose, LOD 0, prop space
    fuhgl::math::Vec3 pivot{};               ///< always the origin (base center)
    std::vector<AssetSocket> sockets;        ///< prop space, rest pose
    std::vector<PropCollider> colliders;     ///< prop space, rest pose
    std::vector<PropLightHint> lights;
    std::uint64_t contentHash = 0;           ///< FNV-1a of version, id, LOD 0 meshes and metadata
};

/// Generates one prop. Invalid parameters return false and leave `out`
/// untouched. Bounded work (fixed part counts, <= 48 segments), deterministic
/// for equal parameters and generator version.
bool generateMedievalProp(const MedievalPropParams& params, MedievalPropData& out,
                          std::string* error = nullptr);

/// Merges all parts of one LOD in the rest pose into one prop-space mesh.
/// `slot` < 0 merges every material slot, otherwise only that slot index.
/// Returns false for an invalid LOD or slot index.
bool bakeMedievalProp(const MedievalPropData& prop, int lod, fuhgl::render::MeshData& out, int slot = -1);

} // namespace fuhglgraphics::procedural
