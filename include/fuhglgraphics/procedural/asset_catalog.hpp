#pragma once

/// @file asset_catalog.hpp
/// @brief PA-3a: the generator catalog of the content track. One place that says which generators
/// exist, which kinds and parameters they accept (with ranges), which version they are at, and a
/// serializable AssetDefinition (generator + kind + seed + parameters) that reproduces an asset.
/// Editors, MCP tools and game projects (FuhGameEngine) store the definition, not the mesh.
///
/// Generators: the three standalone prop generators (`prop.medieval`, `prop.antique`,
/// `prop.modern`, 30 kinds each) and the two level generators (`level.dungeon`, `level.cave`;
/// one kind each, "level"). CPU only: no GL, no scene, no ECS; the definition never holds GL
/// handles or meshes.
///
/// Identity, from coarse to fine:
///  - `assetTypeId`       "prop.medieval:chest"         the kind of asset, stable forever
///  - `assetInstanceKey`  "prop.medieval:chest@v1#<16 hex>"  type + generator version + a hash of
///                        seed and the *fully resolved* parameters — the cache key: two definitions
///                        that differ only in omitted-versus-default parameters share it.
///
/// File layout (`assetDefinitionToJson`, strict loader `assetDefinitionFromJson`):
/// @code
/// { "format": "fuhglgraphics.asset", "formatVersion": 1,
///   "generator": "prop.medieval", "generatorVersion": 1, "kind": "chest", "seed": 7,
///   "params": { "scale": 1, "variation": 0.5, "wear": 0.25, "wood": "oak",
///               "radialSegments": 16, "lodCount": 3, "lit": true } }
/// @endcode

#include "cave_level.hpp"
#include "dungeon_level.hpp"
#include "era.hpp"
#include "prop_asset.hpp"

#include <fuhglgraphics/io/json.hpp>

#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

/// Version of the definition FILE layout (not of any generator). A file with a higher number is
/// rejected by assetDefinitionFromJson.
inline constexpr int kAssetDefinitionFormatVersion = 1;

/// One accepted parameter of a generator, with the range the generator really enforces.
struct AssetParamSpec {
    /// RoomRoles: a list `[{"room": 3, "type": "vault"}, ...]` (dungeon room role overrides; `values` = the
    /// accepted role names, `max` = the longest list, default = empty, stored sorted by room).
    enum class Type { Int, Float, Bool, Enum, RoomRoles };
    std::string key;
    Type type = Type::Float;
    double min = 0.0;                 ///< Int / Float: inclusive lower bound
    double max = 0.0;                 ///< Int / Float: inclusive upper bound (RoomRoles: longest list)
    double def = 0.0;                 ///< default (Bool: 0/1; Enum: index into `values`)
    std::vector<std::string> values;  ///< Enum: the accepted names, in enumerator order (RoomRoles: the role names)
    std::string doc;
};

/// What a generator produces (and therefore which generateAsset overload runs it).
enum class AssetOutput { Prop, DungeonLevel, CaveLevel };

/// One generator of the catalog.
struct AssetGeneratorInfo {
    std::string id;                   ///< "prop.medieval", "level.dungeon" — stable forever
    AssetOutput output = AssetOutput::Prop;
    std::string title;
    Era era = Era::Modern;
    unsigned version = 0;             ///< generator version: changes when the output for equal input changes
    std::vector<std::string> kinds;   ///< stable kind keys, in enumerator order ("chest", "plank_door", ...);
                                      ///< level generators have the single kind "level"
    std::vector<AssetParamSpec> params; ///< accepted parameters besides `kind` and `seed`
};

/// All generators of the catalog, in a fixed order (built once, thread-safe).
const std::vector<AssetGeneratorInfo>& assetGenerators();
/// The generator with this id, or nullptr.
const AssetGeneratorInfo* findAssetGenerator(const std::string& id);

/// Everything needed to reproduce one asset. `params` is a JSON object holding only the members
/// that differ from the defaults (or all of them); `resolveAssetParams` fills in the rest.
struct AssetDefinition {
    std::string generator;            ///< AssetGeneratorInfo::id
    std::string kind;                 ///< one of AssetGeneratorInfo::kinds
    unsigned seed = 1;
    /// Generator version the definition was made with; 0 = "the current one" (a definition
    /// built in code). Loaded files carry the stored value, see assetDefinitionStale().
    unsigned generatorVersion = 0;
    io::Json params;                  ///< object (or null = all defaults)
};

/// Checks the definition against the catalog: known generator and kind, every parameter known,
/// of the right type and inside its range, version not newer than this build. Out-of-range values
/// are errors, never clamped. `err` names the offender (`params.scale: 9 is above the maximum 4`).
bool validateAssetDefinition(const AssetDefinition& def, std::string* err = nullptr);

/// The parameter object with every member present (the defaults filled in for the ones the
/// definition leaves out). Returns a null Json for an invalid definition.
io::Json resolveAssetParams(const AssetDefinition& def);

/// True when the definition was made with an OLDER generator version than this build has: it still
/// generates, but not necessarily the same asset (the cached result must be rebuilt, the user told).
bool assetDefinitionStale(const AssetDefinition& def);

/// "prop.medieval:chest" ("" for an invalid definition).
std::string assetTypeId(const AssetDefinition& def);
/// Cache key, see the file comment ("" for an invalid definition). Includes the generator version
/// (the current one when `def.generatorVersion` is 0), the seed and the resolved parameters.
std::string assetInstanceKey(const AssetDefinition& def);

/// Complete file layout (all parameters written, generatorVersion filled in).
io::Json assetDefinitionToJson(const AssetDefinition& def);
/// Strict loader: unknown key, wrong type, out-of-range value, unknown generator or kind, a newer
/// file or generator version is an error that names the key; `out` is untouched on failure.
bool assetDefinitionFromJson(const io::Json& j, AssetDefinition& out, std::string* err = nullptr);
std::string assetDefinitionToString(const AssetDefinition& def, int indent = 2);
bool assetDefinitionFromString(const std::string& text, AssetDefinition& out, std::string* err = nullptr);

/// Generates the asset (props: PropAsset with LOD chain, sockets, colliders, `contentHash`).
/// Fails with the validation message for an invalid definition, or when the generator produces
/// another output type (`generator: 'level.cave' does not produce a PropAsset`). Same definition
/// and generator version give the same `contentHash`. Does not touch `out` on failure.
bool generateAsset(const AssetDefinition& def, PropAsset& out, std::string* err = nullptr);
/// Same for `level.dungeon` (DungeonLevel).
bool generateAsset(const AssetDefinition& def, DungeonLevel& out, std::string* err = nullptr);
/// Same for `level.cave` (CaveLevel).
bool generateAsset(const AssetDefinition& def, CaveLevel& out, std::string* err = nullptr);

} // namespace fuhglgraphics::procedural
