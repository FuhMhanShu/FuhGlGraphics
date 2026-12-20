#pragma once

/// @file worldgen_json.hpp
/// @brief JSON round-trip for WorldGenParams: a world is (kWorldVersion, WorldGenParams), so
/// saving the params saves the world (pure CPU, no GL, no extra dependency — uses io/json.hpp).
///
/// File layout:
/// @code
/// { "format": "fuhglgraphics.worldgen", "worldVersion": 4, "params": { "mode": "world", "seed": 7, ... } }
/// @endcode
/// Every value member of WorldGenParams (incl. the nested roads / bridges / clutterParams / wind)
/// is written, so a file is complete and does not depend on later changes of the defaults.
/// Floats are written as shortest-exact doubles: the round trip is bit-exact, so the loaded
/// params reproduce the same world hash. Not saved (runtime-only): progress, cancel, stageHooks,
/// importedTerrain, geoFeatures.
///
/// Loading is strict: an unknown key, a wrong type, a non-integer value for an integer member or
/// an unknown enum name is an error (a typo must not silently fall back to a default). Members
/// that are missing keep the value they have in the `out` argument, so a partial file works as
/// an override on top of a preset (`out = worldPresetParams(7)`).

#include "worldgen.hpp"

#include <fuhglgraphics/io/json.hpp>

#include <string>

namespace fuhglgraphics::procedural {

/// @brief Serializes every saved member of `p` (see file comment) into the file layout above.
io::Json worldGenParamsToJson(const WorldGenParams& p);

/// @brief Reads the file layout above (the "params" object is required, "format" and
/// "worldVersion" are optional). On success `out` is replaced, otherwise it is left untouched and
/// `err` names the offending key (for example `params.roads.bridges.techLevel: expected a number`).
/// `worldVersion` (optional) receives the version stored in the file, or kWorldVersion when the
/// file has none. A file written by a NEWER engine (worldVersion > kWorldVersion) is rejected.
/// An OLDER version loads, but its seed may no longer reproduce the same world: compare
/// `*worldVersion` with kWorldVersion to tell.
bool worldGenParamsFromJson(const io::Json& j, WorldGenParams& out, std::string* err = nullptr,
                            int* worldVersion = nullptr);

/// @brief Text forms: worldGenParamsToJson + io::writeJson, and io::parseJson +
/// worldGenParamsFromJson (a syntax error is reported in `err`).
std::string worldGenParamsToString(const WorldGenParams& p, int indent = 2);
bool worldGenParamsFromString(const std::string& text, WorldGenParams& out,
                              std::string* err = nullptr, int* worldVersion = nullptr);

} // namespace fuhglgraphics::procedural
