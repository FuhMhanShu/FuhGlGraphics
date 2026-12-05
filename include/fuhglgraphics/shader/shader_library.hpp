#pragma once

/// @file shader_library.hpp
/// @brief Central shader system (Milestone B1): named shader sources -> preprocessing
/// (#include, defines) -> compile/link -> program-binary cache, with readable errors,
/// hot reload and statistics. Qt-free.
///
/// - **Sources** are registered by virtual name ("deferred/lighting.frag"). Embedded sources
///   (C++ strings) are the default; setSourceDirectory(dir) lets files under `dir` with the
///   same relative name override them — exportSources(dir) writes the embedded set there to
///   start editing. Disk files are watched for hot reload (pollChanges()).
/// - **Asset database** (B4): attachAssets(db, "shaders/") resolves names through the project's
///   AssetDatabase (`<prefix><name>`): lookup order is override directory > database > embedded.
///   Change tracking uses the database's content hash (pollChanges() rescans the project), so a
///   shader edited in the project folder hot-reloads like an override file, and a database
///   file shadows an embedded source of the same name.
/// - **Preprocessing** (pure CPU, unit-testable): `#include "name"` (relative to the including
///   file first, then from the library root; `#pragma once`; cycles and depth > 32 are
///   errors), `#version` stays first (the root's, or the first one found in an include;
///   further `#version` lines in includes are dropped), defines are inserted right after it.
///   Every output line remembers its origin (file, line), so compiler logs are mapped back
///   to `file:line` without relying on driver `#line` semantics (mapCompilerLog()).
/// - **Program cache**: build() keys the program by a 64-bit hash of all preprocessed stage
///   texts + the GL driver; a hit loads the stored program binary (glProgramBinary, GL 4.1 /
///   ARB_get_program_binary) instead of compiling — in memory (on by default: resize/
///   recreate costs no compile) and optionally on disk (setBinaryCacheDirectory: fast start).
///   A rejected binary (driver update) falls back to a normal compile. Content-addressed: an
///   edited source changes the key, so stale entries are never used.
/// - build() expects a *freshly created* program object (Program::create()/Material::create());
///   fuhgl::Program's location cache/isLinked() are only maintained by its own link().

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace fuhgl {
class Program;
} // namespace fuhgl

namespace fuhglgraphics::assets {
class AssetDatabase;
} // namespace fuhglgraphics::assets

namespace fuhglgraphics::shader {

enum class Stage { Vertex, Fragment, Geometry, Compute };
const char* stageName(Stage s);

struct Define {
    std::string name;
    std::string value; ///< empty = `#define NAME`
};

/// @brief One stage of a program: root source text + its virtual name (used for includes
/// relative to it and in error messages). Use ShaderLibrary::source(name) for library files.
struct StageDesc {
    Stage stage = Stage::Fragment;
    std::string source;
    std::string name;
};

struct ProgramDesc {
    std::string name;              ///< for logs/statistics
    std::vector<StageDesc> stages;
    std::vector<Define> defines;   ///< applied to every stage (permutation)
};

struct LineOrigin {
    int file = -1; ///< index into PreprocessResult::files, -1 = generated (defines)
    int line = 0;  ///< 1-based line in that file
};

struct PreprocessResult {
    bool ok = false;
    std::string text;                 ///< ready to compile
    std::string error;                ///< include errors (file:line: message)
    std::vector<std::string> files;   ///< [0] = root, then includes in first-use order
    std::vector<LineOrigin> lines;    ///< origin of output line i+1
    /// @brief "file:line" of a 1-based output line ("?" when out of range).
    std::string location(int outputLine) const;
};

/// @brief Rewrites the line references of a GL info log ("0:12(5): error", "0(12) : error",
/// "ERROR: 0:12: ...") to "file:line: ..." via the preprocess line table. Unknown formats
/// pass through unchanged.
std::string mapCompilerLog(const std::string& log, const PreprocessResult& pp);

/// @brief 64-bit FNV-1a (cache keys).
std::uint64_t hash64(const std::string& data, std::uint64_t seed = 1469598103934665603ull);

struct ShaderStats {
    std::uint32_t builds = 0;       ///< build() calls
    std::uint32_t compiles = 0;     ///< programs compiled + linked from source
    std::uint32_t memoryHits = 0;   ///< loaded from the in-memory binary cache
    std::uint32_t diskHits = 0;     ///< loaded from the on-disk binary cache
    std::uint32_t diskWrites = 0;
    std::uint32_t binaryRejects = 0; ///< cached binary refused by the driver (recompiled)
    std::uint32_t failures = 0;     ///< preprocess/compile/link errors
    double compileMs = 0.0;         ///< CPU time spent compiling + linking
    double loadMs = 0.0;            ///< CPU time spent loading binaries
};

class ShaderLibrary {
public:
    ShaderLibrary() = default;
    ShaderLibrary(const ShaderLibrary&) = delete;
    ShaderLibrary& operator=(const ShaderLibrary&) = delete;

    /// @brief Process-wide library (the engine's systems register their sources here).
    static ShaderLibrary& shared();

    // --- sources -------------------------------------------------------------------------
    /// @brief Registers/replaces an embedded source under a virtual name ("dir/file.glsl").
    void addSource(const std::string& name, std::string text);
    bool hasSource(const std::string& name) const;
    /// @brief The current text of `name`: the override file under sourceDirectory() when it
    /// exists, else the embedded text. `found` = false (and "") when neither exists.
    std::string source(const std::string& name, bool* found = nullptr) const;
    std::vector<std::string> sourceNames() const;
    /// @brief Directory whose files override embedded sources of the same relative name
    /// ("" = none). Overridden files are watched by pollChanges().
    void setSourceDirectory(const std::string& dir);
    std::string sourceDirectory() const;
    /// @brief Resolves sources through a project database as well (nullptr = detach). Names map
    /// to `<pathPrefix><name>`; the database is not owned and must outlive the library (or be
    /// detached). With `autoScan`, pollChanges() calls db->scan() first.
    void attachAssets(assets::AssetDatabase* db, const std::string& pathPrefix = "shaders/", bool autoScan = true);
    assets::AssetDatabase* assets() const;
    /// @brief Writes every embedded source to `dir/<name>` (creating directories). Returns
    /// the number of files written, -1 on error.
    int exportSources(const std::string& dir) const;

    // --- preprocessing -------------------------------------------------------------------
    PreprocessResult preprocess(const std::string& rootSource, const std::string& rootName,
                                const std::vector<Define>& defines = {}) const;

    // --- programs ------------------------------------------------------------------------
    /// @brief Preprocesses, then loads the cached binary or compiles + links into `target`
    /// (a freshly created program). On failure `log` (if given) receives the mapped
    /// compiler/link log and the error is also kept in lastError(). Needs a current context.
    bool build(fuhgl::Program& target, const ProgramDesc& desc, std::string* log = nullptr);
    void setMemoryCacheEnabled(bool on);
    bool memoryCacheEnabled() const;
    /// @brief Directory for the on-disk program-binary cache ("" = off, default).
    void setBinaryCacheDirectory(const std::string& dir);
    std::string binaryCacheDirectory() const;
    void clearMemoryCache();
    std::size_t memoryCacheBytes() const;
    /// @brief True when the context can save/load program binaries (checked at first build).
    bool binariesSupported() const;

    // --- hot reload ----------------------------------------------------------------------
    /// @brief Checks the modification time of every override file a built program used;
    /// returns true (and bumps generation()) when any changed since it was read.
    bool pollChanges();
    /// @brief Starts watching a source for pollChanges() without a build (build() does this
    /// for every file a program used).
    void watchSource(const std::string& name);
    /// @brief Incremented by every detected change — owners compare it to rebuild.
    std::uint64_t generation() const;
    /// @brief Files (virtual names) the last build of program `programName` depended on.
    std::vector<std::string> dependenciesOf(const std::string& programName) const;

    ShaderStats stats() const;
    void resetStats();
    std::string lastError() const;

private:
    struct Binary {
        std::uint32_t format = 0;
        std::vector<unsigned char> data;
    };
    std::string driverId() const; // GL_RENDERER + GL_VERSION (binaries are driver-specific)
    bool loadBinary(fuhgl::Program& target, const Binary& b);
    bool storeBinary(fuhgl::Program& target, Binary& out);
    std::string diskPath(std::uint64_t key) const;
    bool readDisk(std::uint64_t key, Binary& out) const;
    void writeDisk(std::uint64_t key, const Binary& b);
    void watch(const std::string& name);
    std::string overridePath(const std::string& name) const;
    bool readFromAssets(const std::string& name, std::string& out) const;
    long long stampOf(const std::string& name) const; // override mtime, else database hash, else -1

    mutable std::recursive_mutex mutex_;
    std::map<std::string, std::string> embedded_;
    std::string sourceDir_;
    std::string binaryDir_;
    assets::AssetDatabase* assets_ = nullptr;
    std::string assetPrefix_;
    bool assetAutoScan_ = true;
    bool memoryCache_ = true;
    std::map<std::uint64_t, Binary> binaries_;
    std::map<std::string, long long> watched_; ///< override file -> mtime when read
    std::map<std::string, std::vector<std::string>> deps_;
    std::uint64_t generation_ = 0;
    int binarySupport_ = -1; ///< -1 unknown, 0 no, 1 yes
    ShaderStats stats_;
    std::string lastError_;
};

} // namespace fuhglgraphics::shader
