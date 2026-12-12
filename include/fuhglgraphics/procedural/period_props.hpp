#pragma once

/// @file period_props.hpp
/// @brief PA-2c: standalone procedural antique and modern props, the counterparts of
/// the medieval set (medieval_props.hpp): the same five families, output types
/// (prop_asset.hpp), LOD chain, articulated parts, sockets, collider and light hints.
/// CPU only: no GL context, no world generator, no scene/ECS/prefab/editor types.
///
/// Material profiles: antique props use wood, bronze, iron, stone, marble,
/// terracotta, gold, cloth, leather, wax, straw, horn, rope and open flame; modern
/// props use wood, steel, aluminum, iron, bronze (brass), stone, marble, glass,
/// plastic, rubber, ceramic, cloth, leather, rope, cardboard and electric Lamp
/// emitters (no open flame). See propMaterialAllowed().

#include "prop_asset.hpp"

#include <string>

namespace fuhglgraphics::procedural {

/// Bump when any generated geometry or metadata changes for the same parameters.
inline constexpr unsigned kAntiquePropGeneratorVersion = 1;
inline constexpr unsigned kModernPropGeneratorVersion = 1;

/// Stable order; values are serializable. Append new kinds at the end only.
enum class AntiquePropKind {
    // furniture
    Klismos = 0, SellaCurulis, Kline, TripodTable, Throne, Armarium,
    // doors
    PanelDoor, TempleDoor, Hatch, LatticeGate,
    // tools
    Sickle, Dolabra, Hoe, Trident, Quern,
    // containers
    Amphora, Pithos, Hydria, Arca, Basket,
    // lighting
    OilLamp, Candelabrum, Laterna, TripodBrazier, Polycandelon,
    // PA-2d additions (appended; families: furniture, furniture, tool, container, lighting)
    Cartibulum, Ara, Libra, Krater, LampBracket,
};
inline constexpr int kAntiquePropKindCount = 30;

/// Stable order; values are serializable. Append new kinds at the end only.
enum class ModernPropKind {
    // furniture
    Desk = 0, OfficeChair, Sofa, Bed, Bookcase, BarStool,
    // doors
    FlushDoor, GlassDoor, SlidingDoor, FloorHatch,
    // tools
    ClawHammer, Wrench, Screwdriver, CordlessDrill, StepLadder,
    // containers
    WheelieBin, OilDrum, Jerrycan, CardboardBox, Toolbox,
    // lighting
    DeskLamp, FloorLamp, PendantLamp, WallSconce, WorkLight,
    // PA-2d additions (appended; families: furniture, tool, tool, container, lighting)
    FilingCabinet, FireExtinguisher, Wheelbarrow, PlasticCrate, StreetLight,
};
inline constexpr int kModernPropKindCount = 30;

/// "klismos", "temple_door", ... / "office_chair", "sliding_door", ... (stable
/// keys; nullptr for invalid values) and their inverses.
const char* antiquePropKindName(AntiquePropKind kind);
bool antiquePropKindFromName(const char* name, AntiquePropKind& out);
PropFamily antiquePropFamilyOf(AntiquePropKind kind);
const char* modernPropKindName(ModernPropKind kind);
bool modernPropKindFromName(const char* name, ModernPropKind& out);
PropFamily modernPropFamilyOf(ModernPropKind kind);

/// Parameters, identical in meaning to MedievalPropParams.
struct AntiquePropParams {
    AntiquePropKind kind = AntiquePropKind::Amphora;
    unsigned seed = 1;
    float scale = 1.f;        ///< 0.25..4, uniform around the base pivot
    float variation = .5f;    ///< 0..1, how far the seed moves dimensions/proportions
    float wear = .25f;        ///< 0..1, darkening, patina, chipped paint
    WoodTone wood = WoodTone::Oak;
    int radialSegments = 16;  ///< 6..48, round-part detail of LOD 0
    int lodCount = 3;         ///< 1..3 (LOD 1: half detail, no small fittings; LOD 2: proxy)
    bool lit = true;          ///< lighting props: include the emissive flame geometry
};
struct ModernPropParams {
    ModernPropKind kind = ModernPropKind::Desk;
    unsigned seed = 1;
    float scale = 1.f;
    float variation = .5f;
    float wear = .25f;        ///< 0..1, scuffs, faded plastic, rust on steel
    WoodTone wood = WoodTone::Oak;
    int radialSegments = 16;
    int lodCount = 3;
    bool lit = true;          ///< lighting props: lamps switched on (emissive + light hint)
};

/// Antique prop: id "antique/<family>/<kind>".
struct AntiquePropData : PropAsset {
    AntiquePropData() { era = Era::Antique; generatorVersion = kAntiquePropGeneratorVersion; }
    AntiquePropKind kind = AntiquePropKind::Amphora;
};
/// Modern prop: id "modern/<family>/<kind>".
struct ModernPropData : PropAsset {
    ModernPropData() { era = Era::Modern; generatorVersion = kModernPropGeneratorVersion; }
    ModernPropKind kind = ModernPropKind::Desk;
};

/// Generates one prop. Invalid parameters return false and leave `out`
/// untouched. Bounded work, deterministic for equal parameters and version.
/// Bake with bakeProp().
bool generateAntiqueProp(const AntiquePropParams& params, AntiquePropData& out, std::string* error = nullptr);
bool generateModernProp(const ModernPropParams& params, ModernPropData& out, std::string* error = nullptr);

} // namespace fuhglgraphics::procedural
