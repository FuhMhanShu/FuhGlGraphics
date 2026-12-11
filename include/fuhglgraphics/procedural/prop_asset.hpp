#pragma once

/// @file prop_asset.hpp
/// @brief Shared output types of the standalone period prop generators (PA-2):
/// medieval (medieval_props.hpp), antique and modern (period_props.hpp). CPU only:
/// no GL context, no world generator, no scene/ECS/prefab/editor types.
///
/// Conventions: meters, Y up, +Z is the front of the object, base pivot at y = 0
/// (wall-mounted props: the wall plane is z = 0). Every part's mesh is in that
/// part's local space (pivot at the origin); in the rest pose the part sits at
/// `pivot`. Vertex colors carry the final base color (material color, wood tone,
/// per-part variation and wear), so a renderer can use a white albedo and only
/// apply the slot's metallic / roughness / emissive values.

#include "era.hpp"
#include "game_assets.hpp"

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

/// Prop family, the same five for every period.
enum class PropFamily { Furniture, Door, Tool, Container, Lighting };
/// "furniture", "door", "tool", "container", "lighting" (nullptr for invalid values).
const char* propFamilyName(PropFamily family);

/// Surface materials. Each period admits a subset (see propMaterialAllowed()):
/// medieval: Wood..Flame (no glass, steel, plastic or concrete; lantern windows are
/// horn); antique adds Marble, Terracotta and Gold; modern uses wood, metals,
/// glass, plastics, ceramic, cardboard and electric Lamp emitters (no open flame).
/// Stable order; values are serializable; append only.
enum class PropMaterial {
    Wood = 0, Iron, Bronze, Stone, Cloth, Leather, Wax, Straw, Horn, Rope, Flame,
    Marble, Terracotta, Gold, Glass, Steel, Aluminum, Plastic, Rubber, Ceramic, Cardboard, Lamp,
};
inline constexpr int kPropMaterialCount = 22;
const char* propMaterialName(PropMaterial material);
/// Whether `material` is admissible for props of `era`.
bool propMaterialAllowed(Era era, PropMaterial material);

/// Wood species variant of the Wood slot.
enum class WoodTone { Oak = 0, Pine, Walnut };

/// PBR description of one material slot (renderer-agnostic data).
struct PropMaterialSlot {
    PropMaterial material = PropMaterial::Wood;
    std::string name;         ///< stable slot key, e.g. "wood", "iron"
    fuhgl::math::Vec3 baseColor{1, 1, 1}; ///< representative color (vertex colors vary around it)
    float metallic = 0, roughness = .8f;
    fuhgl::math::Vec3 emissive{};
};

/// One LOD of one part: meshes indexed like PropAsset::materials
/// (an empty MeshData means the slot is unused by this part/LOD).
struct PropPartLod {
    std::vector<fuhgl::render::MeshData> slots;
};

enum class PropJoint { Fixed, Hinge, Slide };

/// Rigid part of a prop. Doors, hatches and lids are separate hinged parts;
/// grilles and sliding doors slide. The consumer animates the transform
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
/// Flames flicker; electric lamps (modern) do not.
struct PropLightHint {
    fuhgl::math::Vec3 position{};
    fuhgl::math::Vec3 color{1.f, .62f, .28f};
    float intensity = 1.f;
    float radius = 4.f;
    bool flicker = true;
};

/// Generated prop of any period (common part of MedievalPropData, AntiquePropData
/// and ModernPropData).
struct PropAsset {
    std::string id;           ///< stable key "<era>/<family>/<kind>"
    Era era = Era::Medieval;
    PropFamily family = PropFamily::Container;
    unsigned generatorVersion = 0;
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

/// Merges all parts of one LOD in the rest pose into one prop-space mesh.
/// `slot` < 0 merges every material slot, otherwise only that slot index.
/// Returns false for an invalid LOD or slot index.
bool bakeProp(const PropAsset& prop, int lod, fuhgl::render::MeshData& out, int slot = -1);

} // namespace fuhglgraphics::procedural
