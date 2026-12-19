#pragma once

/// @file generated_asset.hpp
/// @brief PA-3b: generated assets in the asset pipeline. A `.fgasset` file in the project is an
/// asset definition (procedural/asset_catalog.hpp: generator, kind, seed, parameters). The importer
/// registered by registerGeneratedAssetImporter() generates the asset and stores it as a binary
/// glTF in the AssetDatabase's content-addressed cache; the glTF carries the identity and the
/// complete definition in `asset.extras.fuhglgraphics`.
///
/// What this gives a project:
///  - **Cache**: an unchanged `.fgasset` is never generated again (AssetDatabase derived key =
///    importer + content + settings). The importer version includes the version of every
///    generator in the catalog, so a generator change re-imports exactly the generated assets.
///  - **Export**: the derived bytes are an ordinary .glb (props: one LOD 0 mesh; dungeon and cave
///    levels: one mesh node per part). buildGeneratedAssetGlb() makes the same bytes without a
///    project.
///  - **Identity**: readGeneratedAssetInfo() reads typeId, instanceKey, contentHash and the
///    definition back from a .glb, also from one that was copied out of the cache.
///
/// Not in the glTF (it has no place for them): sockets, colliders, light hints, parts of props and
/// room / chamber graphs. Consumers that need them call generateAsset() with the definition from
/// the extras. CPU only, no GL.

#include <fuhglgraphics/assets/asset_database.hpp>
#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/procedural/asset_catalog.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace fuhglgraphics::content {

/// File extension of an asset definition in a project (lowercase, with the dot).
inline constexpr const char* kGeneratedAssetExtension = ".fgasset";
/// Layout version of the metadata in `asset.extras.fuhglgraphics`.
inline constexpr int kGeneratedAssetInfoVersion = 1;

/// What the glTF says about the asset it holds.
struct GeneratedAssetInfo {
    std::string typeId;             ///< "prop.medieval:chest"
    std::string instanceKey;        ///< cache key, see assetInstanceKey()
    std::string generator;
    unsigned generatorVersion = 0;  ///< version the geometry was generated with (the current one)
    bool stale = false;             ///< the definition was made with an older generator version
    std::string contentHash;        ///< 16 hex digits of PropAsset / DungeonLevel / CaveLevel::contentHash
    io::Json definition;            ///< complete definition (assetDefinitionToJson)
};

/// Generates the asset and writes it as a binary glTF into `glb`. `info` (optional) gets the same
/// metadata that is stored in the file. Invalid definitions fail with the catalog's message;
/// `glb` is untouched on failure.
bool buildGeneratedAssetGlb(const procedural::AssetDefinition& def, std::vector<unsigned char>& glb,
                            GeneratedAssetInfo* info = nullptr, std::string* err = nullptr);

/// Reads the metadata back from a .glb made by buildGeneratedAssetGlb (or from the AssetDatabase's
/// derived bytes of a `.fgasset`). False + message for any other file.
bool readGeneratedAssetInfo(const unsigned char* glb, std::size_t size, GeneratedAssetInfo& out,
                            std::string* err = nullptr);

/// Importer version: changes when the importer or any generator version in the catalog changes.
int generatedAssetImporterVersion();

/// Registers the `.fgasset` importer. Call before AssetDatabase::scan() / importChanged().
void registerGeneratedAssetImporter(assets::AssetDatabase& db);

} // namespace fuhglgraphics::content
