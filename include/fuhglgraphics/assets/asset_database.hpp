#pragma once

/// @file asset_database.hpp
/// @brief Asset database (Milestone B4, phase 7): Source asset -> import settings -> dependency
/// graph -> derived asset (content-addressed cache) -> loaded on demand / asynchronously.
/// Qt-free, no GL.
///
/// - **Stable ids**: every source file under the project root gets a sidecar `<file>.fggmeta`
///   (JSON: 128-bit id + import settings). The id survives renames/moves as long as the
///   sidecar moves with the file; settings are edited there or via setImportSettings().
/// - **Change detection**: size + mtime fast path, FNV-1a 64 content hash otherwise.
/// - **Importers** per extension produce the derived bytes and report dependencies (files they
///   read, e.g. `#include`d shaders, glTF buffers/images). Built in: shaders (`#include`
///   graph, derived = include-resolved text), glTF (`.gltf` external URIs), pass-through
///   (textures, `.glb`, scenes, anything else).
/// - **Incremental import**: the derived key = hash(importer name + version, content,
///   settings, content of every dependency). An asset is re-imported when that key changed
///   or its derived data is missing; importers record transitive dependencies themselves
///   (the shader importer resolves includes recursively), so import order does not matter.
///   Derived data is stored under `<cacheDir>/derived/<key>.bin` — content-addressed:
///   unchanged assets are never re-imported and identical inputs share one entry.
/// - **Index**: the database state is saved in `<cacheDir>/assetdb.json`, so a new session
///   only hashes files whose size/mtime changed.
/// - **Async loading**: loadAsync() reads derived bytes on a worker thread (std::future).

#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace fuhglgraphics::assets {

/// @brief 128-bit stable asset id (random, persisted in the sidecar).
struct AssetId {
    std::uint64_t hi = 0, lo = 0;
    bool valid() const { return hi != 0 || lo != 0; }
    std::string str() const; ///< 32 lowercase hex chars
    static AssetId parse(const std::string& s); ///< invalid id on malformed input
    static AssetId generate();
    bool operator==(const AssetId& o) const { return hi == o.hi && lo == o.lo; }
    bool operator!=(const AssetId& o) const { return !(*this == o); }
    bool operator<(const AssetId& o) const { return hi != o.hi ? hi < o.hi : lo < o.lo; }
};

enum class AssetType { Unknown, Shader, Gltf, Texture, Scene, Material, Data, Generated };
const char* assetTypeName(AssetType t);
/// @brief Type from the file extension (".frag" -> Shader, ".gltf"/".glb" -> Gltf, ...).
AssetType assetTypeFromPath(const std::string& path);

/// @brief Import settings: ordered key/value pairs (part of the derived key).
using ImportSettings = std::map<std::string, std::string>;

struct AssetRecord {
    AssetId id;
    std::string path;            ///< relative to the root, '/' separators
    AssetType type = AssetType::Unknown;
    ImportSettings settings;
    std::uint64_t contentHash = 0;
    std::uint64_t size = 0;
    long long mtime = 0;
    std::vector<std::string> dependencies; ///< relative paths the importer read (besides the source)
    std::uint64_t derivedKey = 0;  ///< 0 = not imported
    std::string error;             ///< last import error ("" = ok)
};

/// @brief What an importer gets and gives.
struct ImportContext {
    std::string root;               ///< project root (absolute)
    std::string path;               ///< source, relative to root
    const ImportSettings* settings = nullptr;
    std::vector<unsigned char> source;            ///< source bytes
    std::vector<unsigned char> derived;           ///< importer output
    std::vector<std::string> dependencies;        ///< relative paths read in addition
    std::string error;                            ///< set on failure
    /// @brief Reads another project file (relative to root, or to the source's directory
    /// when `relativeToSource`) and records it as a dependency. false when missing.
    bool readDependency(const std::string& path, std::vector<unsigned char>& out, bool relativeToSource = true);
};

struct Importer {
    std::string name;
    int version = 1; ///< bump to invalidate all derived data of this importer
    std::function<bool(ImportContext&)> import;
};

struct ScanResult {
    std::vector<std::string> added, modified, removed, unchanged;
};

struct ImportResult {
    std::vector<std::string> imported;   ///< re-imported this time (sorted by path)
    std::vector<std::string> upToDate;   ///< skipped (derived data still valid)
    std::vector<std::string> failed;
};

class AssetDatabase {
public:
    AssetDatabase();
    ~AssetDatabase();
    AssetDatabase(const AssetDatabase&) = delete;
    AssetDatabase& operator=(const AssetDatabase&) = delete;

    /// @brief Opens a project: `root` holds the sources, `cacheDir` the derived data + index
    /// (created when missing; may be inside root — it is skipped while scanning). Loads the
    /// index of a previous session when present. Built-in importers are registered.
    bool open(const std::string& root, const std::string& cacheDir, std::string* err = nullptr);
    bool isOpen() const;

    /// @brief Registers/replaces the importer for an extension (".frag", lowercase, with dot).
    void registerImporter(const std::string& extension, Importer importer);

    /// @brief Walks the root: new files get an id (sidecar written), changed files are
    /// re-hashed, missing ones are removed from the database.
    ScanResult scan();
    /// @brief Imports everything that is out of date (scan() first). Saves the index.
    ImportResult importChanged();

    // --- queries ---------------------------------------------------------------------------
    bool find(const AssetId& id, AssetRecord& out) const;
    bool findByPath(const std::string& path, AssetRecord& out) const;
    std::vector<AssetRecord> records() const; ///< sorted by path
    /// @brief Assets whose import read `path` (directly).
    std::vector<std::string> dependents(const std::string& path) const;

    // --- settings -------------------------------------------------------------------------
    /// @brief Changes the import settings of an asset (written to its sidecar); the next
    /// importChanged() re-imports it.
    bool setImportSettings(const std::string& path, const ImportSettings& settings);

    // --- loading --------------------------------------------------------------------------
    /// @brief Derived bytes of an imported asset (false when not imported / missing).
    bool load(const AssetId& id, std::vector<unsigned char>& out) const;
    /// @brief The *source* text of a project file (path relative to the root) — for consumers
    /// that do their own processing (the shader library keeps include line origins). false
    /// when the file does not exist or the database is closed.
    bool readSource(const std::string& path, std::string& out) const;
    /// @brief load() on a worker thread (the database must outlive the future).
    std::future<std::vector<unsigned char>> loadAsync(const AssetId& id) const;

    /// @brief Writes the index now (importChanged() does it automatically).
    bool saveIndex(std::string* err = nullptr) const;
    std::string indexPath() const;
    std::string derivedPath(std::uint64_t derivedKey) const;

    struct Stats {
        std::uint32_t hashed = 0;    ///< files whose content was hashed in the last scan()
        std::uint32_t imports = 0;   ///< importer runs (cumulative)
        std::uint32_t cacheHits = 0; ///< derived data already present for the computed key
    };
    Stats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// @brief The `#include "x"` targets of a GLSL source (in order, duplicates removed).
std::vector<std::string> shaderIncludes(const std::string& source);

} // namespace fuhglgraphics::assets
