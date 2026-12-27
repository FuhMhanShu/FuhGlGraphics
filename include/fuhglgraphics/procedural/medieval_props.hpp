#pragma once

/// @file medieval_props.hpp
/// @brief PA-2b: standalone procedural medieval props (furniture, doors, tools,
/// containers, lighting) with PBR material slots, a LOD chain, articulated parts,
/// sockets, collider hints and light hints. CPU only: no GL context, no world
/// generator, no scene/ECS/prefab/editor types. Consumers (e.g. an asset/generator
/// catalog) upload the per-slot MeshData and attach their own behavior.
///
/// Shared types and conventions: prop_asset.hpp. Antique and modern
/// counterparts: period_props.hpp.

#include "prop_asset.hpp"

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

/// Bump when any generated geometry or metadata changes for the same parameters.
inline constexpr unsigned kMedievalPropGeneratorVersion = 1;

using MedievalPropFamily = PropFamily;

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
    // PA-2d additions (appended; families: furniture, tool, tool, container, lighting)
    Lectern, Grindstone, Scythe, Cauldron, PricketStand,
    // PA-2e additions for chapels, cells and kitchens (families: furniture, furniture, lighting, furniture, tool)
    Altar, CellGrille, Hearth, ChoppingBlock, Shackles,
    // Armories, libraries and burial chambers (families: tool, tool, tool, tool, furniture, furniture, furniture)
    WeaponRack, ArmorStand, ShieldTrophy, TrainingDummy, Bookcase, Sarcophagus, Statue,
};
inline constexpr int kMedievalPropKindCount = 42;

/// "trestle_table", "plank_door", ... (stable keys; nullptr for invalid values).
const char* medievalPropKindName(MedievalPropKind kind);
/// Inverse of medievalPropKindName().
bool medievalPropKindFromName(const char* name, MedievalPropKind& out);
/// "furniture", "door", "tool", "container", "lighting".
const char* medievalPropFamilyName(MedievalPropFamily family);
MedievalPropFamily medievalPropFamilyOf(MedievalPropKind kind);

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

/// Medieval prop: PropAsset (era Medieval, id "medieval/<family>/<kind>") plus its kind.
struct MedievalPropData : PropAsset {
    MedievalPropData() { era = Era::Medieval; generatorVersion = kMedievalPropGeneratorVersion; }
    MedievalPropKind kind = MedievalPropKind::Chest;
};

/// Generates one prop. Invalid parameters return false and leave `out`
/// untouched. Bounded work (fixed part counts, <= 48 segments), deterministic
/// for equal parameters and generator version.
bool generateMedievalProp(const MedievalPropParams& params, MedievalPropData& out,
                          std::string* error = nullptr);

/// Same as bakeProp().
bool bakeMedievalProp(const MedievalPropData& prop, int lod, fuhgl::render::MeshData& out, int slot = -1);

} // namespace fuhglgraphics::procedural
